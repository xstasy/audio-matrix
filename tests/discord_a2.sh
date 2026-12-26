#!/usr/bin/env bash
# Exercise Discord-style PulseAudio sink-input monitors on a private graph.
set -euo pipefail
for tool in pipewire pipewire-pulse wireplumber pacat parec pactl pw-metadata; do
    command -v "$tool" >/dev/null || { echo "Missing $tool"; exit 77; }
done
if ! version=$(LC_ALL=C wireplumber --version 2>&1) ||
   [[ ! $version =~ ([0-9]+)\.([0-9]+)\.([0-9]+) ]] ||
   (( BASH_REMATCH[1] == 0 && BASH_REMATCH[2] < 5 )); then
    echo "The isolated policy test requires WirePlumber 0.5 or later."
    exit 77
fi

root=$(cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d)
cleanup() {
    local status=$?
    if ((status)); then
        cat "$work"/*.log >&2 || true
    fi
    jobs -pr | xargs -r kill 2>/dev/null || true
    wait || true
    rm -rf -- "$work"
}
trap cleanup EXIT
cd "$work"
export HOME=$work XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data XDG_STATE_HOME=$work/state
export XDG_RUNTIME_DIR=$work PIPEWIRE_RUNTIME_DIR=$work PIPEWIRE_REMOTE=pipewire-0
export PULSE_SERVER=unix:$work/pulse/native DBUS_SESSION_BUS_ADDRESS=unix:path=$work/no-session
unset DISPLAY WAYLAND_DISPLAY PIPEWIRE_CONFIG_DIR PIPEWIRE_CONFIG_NAME WIREPLUMBER_CONFIG_DIR
mkdir -p config/wireplumber/wireplumber.conf.d data/wireplumber/scripts config/pipewire/pipewire.conf.d
cp "$root/routing/90-discord-a2.conf" config/wireplumber/wireplumber.conf.d/
cp "$root/routing/discord-a2.lua" data/wireplumber/scripts/
cat >config/wireplumber/wireplumber.conf.d/99-test.conf <<'EOF'
wireplumber.profiles = {
  main = { hardware.audio = disabled hardware.bluetooth = disabled hardware.video-capture = disabled }
}
EOF
cat >config/pipewire/pipewire.conf.d/99-test.conf <<'EOF'
context.objects = [
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = bus_game
      media.class = Audio/Sink audio.position = [ FL FR ] priority.session = 500 } }
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = voice_out
      media.class = Audio/Source/Virtual audio.position = [ FL FR ] priority.session = 500 } }
]
EOF

await_condition() {
    local attempt
    for ((attempt=0; attempt<100; ++attempt)); do
        if "$@" 2>/dev/null; then return; fi
        sleep 0.03
    done
    echo "Timed out waiting for $*" >&2
    return 1
}
default_mic() { [[ $(pactl get-default-source) == voice_out ]]; }
has_audio() { [[ -s $1 ]] && ! cmp -s -n "$(stat -c %s "$1")" "$1" /dev/zero; }
has_bytes() { [[ -f $1 ]] && (( $(stat -c %s "$1") >= $2 )); }
players_ready() { [[ $(pactl list short sink-inputs | wc -l) == "$1" ]]; }
monitor_player() {
    local name=$1 index=$2
    parec --client-name=discord_capture --stream-name='game capture' --monitor-stream="$index" \
        --latency-msec=10 --format=float32le --channels=2 --rate=48000 >"$name" &
    captures[$name]=$!
}
declare -A captures

pipewire >pipewire.log 2>&1 &
await_condition test -S "$work/pipewire-0"
wireplumber >wireplumber.log 2>&1 &
pipewire-pulse >pulse.log 2>&1 &
await_condition default_mic
pw-metadata -n default 0 audio.matrix.policy.version | grep -F "value:'1'"

# Start with the same kind of transient player that used to receive A2.
# Its audio must never reach a Discord monitor, even when A2 is absent.
pacat --playback --client-name=player -d bus_game --rate=48000 < <(yes game) &
player=$!
await_condition players_ready 1
app=$(pactl list short sink-inputs | cut -f1)
monitor_player transient "$app"
parec -d bus_game.monitor --client-name=ordinary --latency-msec=10 >ordinary &
await_condition has_audio ordinary
[[ ! -s transient ]]

# Use the exact playback command installed by the user service.
pactl load-module module-null-sink sink_name=bus_stream channels=2 rate=48000 >/dev/null
read -ra command < <(sed -n 's/^ExecStart=//p' "$root/routing/audio-matrix-discord.service")
"${command[@]}" &
clock=$!
await_condition players_ready 2
clock_index=$(pactl list short sink-inputs | awk -v app="$app" '$1 != app { print $1 }')
monitor_player main "$clock_index"
await_condition has_bytes main 96000
cmp -n "$(stat -c %s main)" main /dev/zero
monitor_player duplicate "$clock_index"

# Add actual A2 audio, pause/close the unrelated player, then check the
# same monitor still receives one real-time stereo stream and no duplicates.
pacat --playback -d bus_stream --rate=48000 < <(yes A2) &
await_condition has_audio main
kill "$player"
before=$(stat -c %s main)
sleep 0.5
bytes=$(( $(stat -c %s main) - before ))
echo "A2 received $bytes bytes in ~500 ms (expected 192000)"
(( bytes > 96000 && bytes < 384000 ))
[[ ! -s transient && ! -s duplicate ]]
kill "${captures[main]}"
await_condition has_audio duplicate

# Share again. Losing the dedicated player must stop capture even though
# the mix still has active audio. No fallback to other apps or the mic.
kill "${captures[duplicate]}"
monitor_player second "$clock_index"
await_condition has_audio second
kill "$clock"
sleep 0.3
before=$(stat -c %s second)
sleep 0.3
[[ $(stat -c %s second) == "$before" && ! -s transient ]]
default_mic

# Opting out is different from losing the player. Normal system capture
# must resume on the next share without reloading the session manager.
pw-metadata -n default 0 audio.matrix.discord.a2 false Spa:String
pacat --playback --client-name=ordinary_player -d bus_game --rate=48000 < <(yes game) &
get_ordinary() {
    ordinary_index=$(pactl list short sink-inputs | awk -v sink="$(pactl list short sinks | awk '$2=="bus_game"{print $1}')" '$2==sink{print $1;exit}')
    [[ -n $ordinary_index ]]
}
await_condition get_ordinary
monitor_player normal "$ordinary_index"
await_condition has_audio normal
if grep -E 'runtime check failed|stack traceback|Lua runtime error' wireplumber.log; then exit 1; fi
