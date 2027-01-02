#!/usr/bin/env bash
# Exercise the packaged install path and the long-running watchdog in a
# disposable XDG tree. No commands reach the host user manager or audio server.
set -euo pipefail
[[ -x /usr/bin/pacat ]] || exit 77
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
helper=$(realpath "$1")
work=$(mktemp -d)
cleanup() {
    local status=$?
    if ((status)); then cat "$work"/{commands,log,runtime/audio-matrix-recovery/status} >&2 || true; fi
    jobs -pr | xargs -r kill 2>/dev/null || true
    wait || true
    rm -rf -- "$work"
}
trap cleanup EXIT
cd "$work"
export HOME=$work XDG_DATA_HOME="$work/user data" XDG_CONFIG_HOME="$work/config"
export XDG_RUNTIME_DIR="$work/runtime" PIPEWIRE_RUNTIME_DIR="$work/runtime"
export DBUS_SESSION_BUS_ADDRESS="unix:path=$work/no-session" PULSE_SERVER="unix:$work/no-pulse"
export PATH="$work/bin:/usr/bin:/bin" AUDIO_MATRIX_CONFIG="$work/matrix.conf"
assets=app/usr/share/audio-matrix
units=config/systemd/user
mkdir -p bin runtime/audio-matrix-recovery "$assets" config/LocalAudio
cp "$root"/tools/appimage/*.service "$assets/"
printf '%064d\n' 1 > "$assets/bundle-id"
echo '{"target.object":"alsa_output.a0","other":{"target.object":"alsa_output.a1"}}' > matrix.conf
cat > bin/systemctl <<'SH'
#!/bin/bash
set -eu
cd "$HOME"
[[ $1 == --user ]]
shift
case $1 in
    show)
        case $3 in
            InvocationID) cat invocation ;;
            ActiveState) printf 'active\n%.0s' {1..7} ;;
            LoadState,*)
                if [[ -e config/systemd/user/audio-matrix-discord.service ]]; then
                    echo LoadState=loaded
                    echo "FragmentPath=$XDG_CONFIG_HOME/systemd/user/audio-matrix-discord.service"
                else
                    echo LoadState=not-found
                fi
                echo MainPID=42
                echo "ActiveState=$(cat active)"
                echo "UnitFileState=$(cat enabled)" ;;
            *) echo not-found ;;
        esac ;;
    is-enabled|is-active) [[ -f installed ]] ;;
    daemon-reload|start|enable|restart|try-restart|reset-failed|stop|disable)
        echo "$*" >>commands
        case "$*" in
            'enable --now '*) touch installed ;;
            'enable audio-matrix-discord.service') echo enabled > enabled ;;
            'disable audio-matrix-discord.service') echo disabled > enabled ;;
            'stop audio-matrix-discord.service') echo inactive > active ;;
            'restart wireplumber.service') echo replaced > invocation ;;
            'restart audio-matrix.service') if [[ -e repaired ]]; then cp repaired graph; fi ;;
            'start audio-matrix-discord.service'|'restart audio-matrix-discord.service') echo active > active ;;
        esac ;;
    *) exit 1 ;;
esac
SH
cat >bin/pactl <<'SH'
#!/bin/sh
case "$*" in
    '-f json list sinks') echo '[{"name":"alsa_output.a0","index":1},{"name":"alsa_output.a1","index":2},{"name":"bus_stream","index":3}]' ;;
    '-f json list sink-inputs') cat "$HOME/routes" ;;
    '-f json list sources') echo '[{"name":"voice_out"}]' ;;
    *) exit 1 ;;
esac
SH
cat >bin/pw-cli <<'SH'
#!/bin/sh
echo "$*" >>"$HOME/commands"
cp "$HOME/healthy" "$HOME/graph"
SH
printf '#!/bin/sh\nexec cat "%s/graph"\n' "$work" >bin/pw-dump
printf '#!/bin/sh\nexec cat "%s/events"\n' "$work" >bin/journalctl
chmod +x bin/*
mkfifo events
echo first >invocation
echo inactive >active
echo disabled >enabled
{
    sep='['
    for channel in game chat media aux; do
        i=0
        for output in maxwell spdif stream; do
            printf '%s{"sink":%d,"properties":{"node.name":"bus_%s_%s_out"}}' "$sep" "$((++i))" "$channel" "$output"
            sep=,
        done
    done
    echo ']'
} >routes
cat >healthy <<'JSON'
[
{"id":1,"type":"PipeWire:Interface:Node","info":{"props":{"node.name":"bus_stream","media.class":"Audio/Sink"}}},
{"id":2,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"node.name":"matrix_discord_clock","application.process.binary":"pacat","application.process.id":42,"target.object":"bus_stream"}}},
{"type":"PipeWire:Interface:Link","info":{"state":"active","output-node-id":2,"input-node-id":1}},
{"type":"PipeWire:Interface:Link","info":{"state":"active","output-node-id":2,"input-node-id":1}}
]
JSON
cp healthy graph
setup() { "$helper" setup-services "$work/app" "$@" >>log 2>&1; }
status=runtime/audio-matrix-recovery/status
start_watch() {
    : >commands
    : >"$status"
    "$helper" recovery --discord-a2 >>log 2>&1 &
    watcher=$!
    # Close the FIFO to let the watcher reap its journal child.
    exec 3>events
    for ((i=0; i<150; ++i)); do
        if [[ -s $status ]]; then break; fi
        sleep .02
    done
    grep -Fx "$1" "$status"
}
stop_watch() {
    exec 3>&-
    wait "$watcher" || true
}
watch() { start_watch "$1"; stop_watch; }
service="$units/audio-matrix-discord.service"
lua="$XDG_DATA_HOME/wireplumber/scripts/discord-a2.lua"
conf=config/wireplumber/wireplumber.conf.d/90-discord-a2.conf
assert_payloads() {
    for file in "$service" "$lua" "$conf"; do
        head -1 "$file" | grep -q 'Managed by the Audio Matrix'
        tail -n+2 "$file" | cmp - "$root/routing/${file##*/}"
    done
}

# Fresh installation, idempotent relaunch, then adopt an existing standalone
# setup with no player restart and no audio interruption on a staged upgrade.
setup
assert_payloads
grep -Fq 'recovery --discord-a2' "$units/audio-matrix-recovery.service"
grep -Fq "XDG_DATA_HOME=$XDG_DATA_HOME" "$units/audio-matrix-recovery.service"
grep -Fx 'enable audio-matrix-discord.service' commands
grep -Fx 'start audio-matrix-discord.service' commands
grep -Fx 'restart wireplumber.service' commands
: >commands
setup
[[ ! -s commands ]]
# A running service may have lost a filter at startup. Retry only the
# managed filter service, once, and never during a deferred upgrade.
cp matrix.conf original.conf
echo '{"node.name":"voice_out"}' >>matrix.conf
sed 's/"bus_stream"/"voice_out"/' healthy >repaired
setup --defer-audio-restart
[[ ! -s commands ]]
setup
[[ $(cat commands) == 'restart audio-matrix.service' ]]
: >commands
setup
[[ ! -s commands ]]
mv original.conf matrix.conf
cp healthy graph
rm repaired
# During live startup the host holds its lock before the socket appears.
# Publish the missing Media pair only after four incomplete snapshots.
(
    flock -x 4
    mv bin/pw-dump bin/dump-original
    cat >bin/pw-dump <<'SH'
#!/bin/bash
cd "$HOME"
echo check >>checks
if (( $(wc -l <checks) >= 5 )); then cat complete; else cat graph; fi
SH
    chmod +x bin/pw-dump
    python3 - <<'PY'
import json
nodes = json.load(open("healthy"))
names = ["voice_in","voice_out"] + [s["properties"]["node.name"][:-3] + end
    for s in json.load(open("routes")) for end in ("in","out")]
for name in names:
    nodes.append({"type":"PipeWire:Interface:Node","info":{"props":{"node.name":name}}})
json.dump(nodes,open("complete","w"))
json.dump([n for n in nodes if "bus_media_spdif_" not in str(n)],open("graph","w"))
PY
    setup
    [[ ! -s commands ]]
    test -s checks
    mv bin/dump-original bin/pw-dump
    cp healthy graph
) 4>runtime/audio-matrix-graph-v7.sock.lock
for file in "$service" "$lua" "$conf"; do cp "$root/routing/${file##*/}" "$file"; done
printf '%064d\n' 2 >"$assets/bundle-id"
setup --defer-audio-restart
assert_payloads
[[ $(grep '^restart' commands) == 'restart audio-matrix-recovery.service' ]]
# Only the confirmed replacement panel should activate the staged processors.
# A stale panel, a custom unit or a masked unit must not restart them.
mkdir -p app/usr/bin
cp "$helper" app/usr/bin/audio-matrix-helper
activate() { app/usr/bin/audio-matrix-helper restart-updated-audio; }
: >commands
activate
[[ $(cat commands) == 'try-restart audio-matrix.service audio-matrix-participants.service' ]]
: >commands
printf '%064d\n' 1 >"$assets/bundle-id"
activate
[[ ! -s commands ]]
printf '%064d\n' 2 >"$assets/bundle-id"
mv "$units/audio-matrix.service" saved-graph
ln -s /dev/null "$units/audio-matrix.service"
activate
[[ $(cat commands) == 'try-restart audio-matrix-participants.service' ]]
: >commands
mv "$units/audio-matrix-participants.service" saved-participants
echo '# Custom service' >"$units/audio-matrix-participants.service"
activate
[[ ! -s commands ]]
mv saved-graph "$units/audio-matrix.service"
mv saved-participants "$units/audio-matrix-participants.service"
watch Healthy
[[ ! -s commands ]]

# A staged policy update must survive the next watchdog check and an
# ordinary desktop launch without restarting the session manager.
echo '-- older policy' >>"$lua"
setup --defer-audio-restart
assert_payloads
[[ ! -s commands ]]
watch 'Discord A2 WirePlumber reload pending'
setup
[[ ! -s commands ]]
echo after-login >invocation
watch Healthy
[[ ! -s commands && ! -e runtime/audio-matrix-discord.pending ]]

# The existing mixer can lose the A2 sink without losing the other buses.
sed 's/bus_stream/bus_game/g' healthy >graph
watch Healthy
grep -q '^create-node adapter .*"node.name":"bus_stream"' commands
[[ $(wc -l <commands) == 1 ]]

# Explicitly disabled outputs must not be diagnosed as broken or
# re-created, even when recovery is allowed to start the Discord player.
cat >config/LocalAudio/layout.json <<'JSON'
{"version":1,"a1":false,"a2":false,"buses":[
  {"id":"game","name":"Game","slot":0,"icon":"Game"},
  {"id":"chat","name":"Chat","slot":1,"icon":"Chat"}
]}
JSON
cp routes original-routes
echo '[{"sink":1,"properties":{"node.name":"bus_game_maxwell_out"}},{"sink":1,"properties":{"node.name":"bus_chat_maxwell_out"}}]' >routes
sed 's/bus_stream/bus_game/g' healthy >graph
watch Healthy
grep -Fx 'stop audio-matrix-discord.service' commands
grep -Fx 'disable audio-matrix-discord.service' commands
[[ $(wc -l <commands) == 2 ]]
watch Healthy
[[ ! -s commands ]]
rm config/LocalAudio/layout.json
mv original-routes routes

# Deleted managed files, lost enablement and a failed service are recovered
# without restarting PipeWire. Capturing Discord defers a policy reload.
rm "$service" "$lua"
echo failed >active
echo disabled >enabled
sed '$d' healthy >graph
echo ',{"type":"PipeWire:Interface:Node","info":{"props":{"node.name":"discord_capture"}}}]' >>graph
watch 'Discord A2 checking player'
assert_payloads
grep -Fx 'reset-failed audio-matrix-discord.service' commands
grep -Fx 'start audio-matrix-discord.service' commands
grep -Fx 'enable audio-matrix-discord.service' commands
if grep -q restart commands; then exit 1; fi
watch 'Discord A2 WirePlumber reload pending'
[[ ! -s commands ]]
# An active Fluxer reader also delays a disruptive policy reload. Its
# reusable internal sink alone must not keep blocking an update.
sed '$d' healthy >graph
echo ',{"type":"PipeWire:Interface:Node","info":{"props":{"node.name":"fluxer-direct-capture-82-1-stream","target.object":"fluxer-direct-capture-82-1","media.class":"Stream/Input/Audio","stream.capture.sink":true}}}]' >>graph
watch 'Discord A2 WirePlumber reload pending'
[[ ! -s commands ]]
sed '$d' healthy >graph
echo ',{"type":"PipeWire:Interface:Node","info":{"props":{"node.name":"fluxer-direct-capture-82-1","media.class":"Audio/Sink/Internal"}}}]' >>graph
watch Healthy
[[ $(cat commands) == 'restart wireplumber.service' ]]
cp healthy graph
watch Healthy
[[ ! -s commands ]]

# An active process with a disconnected channel should survive one snapshot,
# then trigger only a player restart on the next 20-second health check.
sed '0,/"state":"active"/s//"state":"paused"/' healthy >graph
start_watch 'Discord A2 player offline'
[[ ! -s commands ]]
for ((i=0; i<260; ++i)); do
    if [[ -s commands ]]; then break; fi
    sleep .1
done
[[ $(cat commands) == 'restart audio-matrix-discord.service' ]]
stop_watch
cp healthy graph

# User settings govern repairs. Deliberately disabled, symlinked, and custom
# configurations must never be adopted or partially overwritten.
echo broken >>"$lua"
printf '[General]\nautomatic=false\n' >config/LocalAudio/Recovery.ini
watch 'Discord A2 files need repair'
[[ ! -s commands ]]
tail -1 "$lua" | grep -Fx broken
printf '[General]\nfull=false\n' >config/LocalAudio/Recovery.ini
watch 'Discord A2 WirePlumber reload pending'
assert_payloads
[[ ! -s commands ]]
echo new-session >invocation
watch Healthy
[[ ! -s commands ]]
printf '[General]\nautomatic=false\n' >config/LocalAudio/Recovery.ini
echo inactive >active
start_watch 'Discord A2 player offline'
[[ ! -s commands ]]
kill -USR1 "$watcher"
for ((i=0; i<80; ++i)); do
    if grep -Fxq Healthy "$status"; then break; fi
    sleep .1
done
grep -Fx Healthy "$status"
grep -Fx 'start audio-matrix-discord.service' commands
if grep -q 'restart pipewire.service' commands; then exit 1; fi
stop_watch
mv "$conf" "$conf.disabled"
rm "$service"
setup
watch Healthy
[[ ! -e $service && ! -e $conf ]]
mv "$conf.disabled" "$conf"
echo custom >"$lua"
watch 'Discord A2 unmanaged discord-a2.lua'
[[ ! -s commands && ! -e $service && $(cat "$lua") == custom ]]
mv "$lua" saved
ln -s "$work/saved" "$lua"
setup
[[ -L $lua && ! -e $service && $(cat saved) == custom ]]
