#!/usr/bin/env bash
# Run two independent LADSPA paths with a third unprocessed stream. Isolate
# the complete desktop audio session including policy, metadata and storage.
set -euo pipefail
for program in pipewire pipewire-pulse wireplumber pacat parec pactl pw-dump pw-link python3; do
    command -v "$program" >/dev/null || exit 77
done
wireplumber --version | grep -Eq '0\.[0-4]\.' && exit 77
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
harness=$(realpath "$1")
work=$(mktemp -d)
cleanup() {
    local status=$?
    if ((status)); then
        cat "$work"/*.log >&2 || true
        cat "$work"/ids >&2 || true
        pw-dump | python3 -c 'import json,sys; print([(p["object.serial"],p.get("audio.matrix.owner"),p["node.name"]) for x in json.load(sys.stdin) if x["type"].endswith(":Node") and (p:=x["info"]["props"])])' >&2 || true
        pw-link -iol >&2 || true
        pactl list short sink-inputs >&2 || true
    fi
    jobs -pr | xargs -r kill 2>/dev/null || true
    wait || true
    rm -rf -- "$work"
}
cd "$work"
export HOME=$work XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data XDG_STATE_HOME=$work/state
export XDG_RUNTIME_DIR=$work PIPEWIRE_RUNTIME_DIR=$work PIPEWIRE_REMOTE=pipewire-0
export PULSE_SERVER=unix:$work/pulse/native DBUS_SESSION_BUS_ADDRESS=unix:path=$work/no-session
unset DISPLAY WAYLAND_DISPLAY PIPEWIRE_CONFIG_DIR PIPEWIRE_CONFIG_NAME WIREPLUMBER_CONFIG_DIR
# A successful test requires loading the absolute voice.so path.
export LADSPA_PATH="$work/empty"
trap cleanup EXIT
mkdir -p config/wireplumber/wireplumber.conf.d data/wireplumber/scripts config/pipewire/pipewire.conf.d empty
cp "$root/routing/90-discord-a2.conf" config/wireplumber/wireplumber.conf.d/
cp "$root/routing/discord-a2.lua" data/wireplumber/scripts/
cat >config/wireplumber/wireplumber.conf.d/99-test.conf <<'CONF'
wireplumber.profiles = {
  main = { hardware.audio = disabled hardware.bluetooth = disabled hardware.video-capture = disabled }
}
CONF
cat >config/pipewire/pipewire.conf.d/99-test.conf <<'CONF'
context.objects = [
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = bus_game
      media.class = Audio/Sink audio.position = [ FL FR FC LFE RL RR SL SR ] priority.session = 500 } }
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = bus_media
      media.class = Audio/Sink audio.position = [ FL FR FC LFE RL RR SL SR ] priority.session = 300
      monitor.channel-volumes = true } }
]
CONF
await_condition() {
    local attempt
    for ((attempt=0; attempt<100; ++attempt)); do
        if "$@" 2>/dev/null; then return; fi
        sleep .04
    done
    echo "Timed out waiting for $*" >&2
    return 1
}
pipewire >pipewire.log 2>&1 &
await_condition test -S "$work/pipewire-0"
wireplumber >wireplumber.log 2>&1 &
pipewire-pulse >pulse.log 2>&1 &
has_sink() { pactl list short sinks | awk -v name="$1" '$2 == name { found = 1 } END { exit !found }'; }
await_condition has_sink bus_media
# Three streams carry tones on separate speaker positions. Measuring their
# amplitudes at one common monitor detects cross-talk or shared gain.
python3 - <<'PY'
import array, math
for label,levels in [("fixed",[0,0,.1,0,0,0,0,0]), ("auto",[.06,.03,0,.01,0,0,0,0]), ("other",[0,0,0,0,0,0,.08,0])]:
    samples=array.array('f',(gain*math.sin(2*math.pi*i/48) for i in range(48) for gain in levels))
    with open(label+".pcm","wb") as f: (samples * 25000).tofile(f)
PY
audio=(--raw --rate=48000 --format=float32le --channels=8 --channel-map=front-left,front-right,front-center,lfe,rear-left,rear-right,side-left,side-right)
for src in fixed auto other; do
    # The control stream should have a working link to Media before the
    # test attempts a reassignment to another stream's private gain sink.
    destination=bus_game
    if [[ $src == other ]]; then destination=bus_media; fi
    pacat --playback "${audio[@]}" --client-name=SameBrowser --stream-name="$src" -d "$destination" <"$src.pcm" >"$src.log" 2>&1 &
done
streams() {
    pactl -f json list sink-inputs >streams.json
    pw-dump >graph.json
    python3 - <<'PY' >ids
import json
streams=json.load(open("streams.json"))
nodes={str(obj["info"]["props"]["object.serial"]):obj["info"]["props"] for obj in json.load(open("graph.json"))
       if obj["type"].endswith(":Node")}
for s in ("fixed","auto","other"):
    app=next(x for x in streams if x["properties"].get("media.name")==s)
    serial=str(app["properties"]["object.serial"])
    assert nodes[serial]["media.name"]==s
    print(app["index"],serial)
PY
}
await_condition streams
read -r fixed fixed_serial <ids
read -r auto auto_serial < <(sed -n '2p' ids)
read -r other _ < <(sed -n '3p' ids)
mkfifo commands
exec 3<>commands
"$harness" "$fixed_serial" "$auto_serial" <commands >results.log 2>effects.log &
runner=$!
await_condition test -s results.log
read -r fixed_sink auto_sink <results.log
await_condition has_sink "$fixed_sink"
await_condition has_sink "$auto_sink"
has_ports() {
    pw-link -io | grep -Fx "$1:playback_SR" >/dev/null &&
        pw-link -il | grep -F -- "|<- ${1}_out:output_FL" >/dev/null
}
await_condition has_ports "$fixed_sink"
await_condition has_ports "$auto_sink"
pactl move-sink-input "$fixed" "$fixed_sink"
pactl move-sink-input "$auto" "$auto_sink"
on_sink() {
    pactl -f json list sinks >sinks.json
    pactl -f json list sink-inputs | python3 -c '
import json,sys
sink=next(x["index"] for x in json.load(open("sinks.json")) if x["name"]==sys.argv[2])
assert any(str(x["index"])==sys.argv[1] and x["sink"]==sink for x in json.load(sys.stdin))
' "$1" "$2"
}
await_condition on_sink "$fixed" "$fixed_sink"
await_condition on_sink "$auto" "$auto_sink"
await_condition on_sink "$other" bus_media
# A stream with the same application identity must not enter another
# stream's filter even if a desktop policy mistakenly selects that sink.
pactl move-sink-input "$other" "$auto_sink" || true
sleep .25
on_sink "$other" bus_media
parec --latency-msec=30 "${audio[@]}" -d bus_media.monitor >mix.pcm 2>record.log &
capture=$!
enough() { (( $(stat -c %s mix.pcm) >= $1 )); }
# Anchor the three windows to actual capture positions. Account for the
# PulseAudio bridge taking time to start, especially on loaded builders.
await_condition enough 4800000
stat -c %s mix.pcm >offsets
echo trim >&3
await_condition grep -q '^trim ' results.log
await_condition enough "$(( $(tail -1 offsets) + 2400000 ))"
stat -c %s mix.pcm >>offsets
echo mute >&3
await_condition grep -q '^mute ' results.log
await_condition enough "$(( $(tail -1 offsets) + 1152000 ))"
stat -c %s mix.pcm >>offsets
echo done >&3
kill "$capture"
wait "$capture" || true
grep -q '^done ' results.log || await_condition grep -q '^done ' results.log
python3 - <<'PY'
import math,array
x=array.array('f',open('mix.pcm','rb').read())
assert len(x)>48000*8*5
def levels(offset):
    end=int(offset)//32*8
    window=x[end-9600*8:end]
    return [math.sqrt(2*sum(t*t for t in window[c::8])/(len(window)/8)) for c in range(8)]
before,after,muted=map(levels,open("offsets"))
print(before, after, muted)
for a in [before,after,muted]:
    assert abs(a[6]-.08)<.002, "Other stream volume changed"
    assert abs(a[0]/a[1]-2)<.005 and abs(a[0]/a[3]-6)<.005, "Unlinked surround processing"
    assert max(a[4],a[5],a[7])<.0001, "Unexpected speaker signal"
assert abs(before[2]-.1*10**(-6/20))<.002 and abs(after[2]-before[2])<.002
assert muted[2]<.0001, "Per-stream mute leaked"
# 1 kHz sine, 2 main channels. LFE is excluded from the LUFS estimate.
assert abs(10*math.log10((before[0]**2+before[1]**2)/2)+23)<1
assert abs(20*math.log10(after[0]/before[0])+6)<.3
PY
echo quit >&3
wait "$runner"
if grep -E 'runtime check failed|stack traceback|Lua runtime error' wireplumber.log; then exit 1; fi
