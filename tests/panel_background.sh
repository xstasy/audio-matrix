#!/usr/bin/env bash
# Complete background app exercise. Use a private graph, private Pulse bridge,
# no real devices, no desktop bus, no installed settings and no user services.
set -euo pipefail
for tool in pipewire pipewire-pulse wireplumber pw-link pw-dump pactl parec python3; do
    command -v "$tool" >/dev/null || exit 77
done
wireplumber --version | grep -Eq '0\.[0-4]\.' && exit 77
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
panel=$(realpath "$1")
helper=$(dirname "$panel")/audio-matrix-helper
export LADSPA_PATH
LADSPA_PATH=$(dirname "$panel")
work=$(mktemp -d)
cd "$work"
export HOME=$work XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data XDG_STATE_HOME=$work/state
export XDG_RUNTIME_DIR=$work PIPEWIRE_RUNTIME_DIR=$work PIPEWIRE_REMOTE=pipewire-0
export PULSE_SERVER=unix:$work/pulse/native DBUS_SESSION_BUS_ADDRESS=unix:path=$work/no-session
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$work/no-system XDG_CURRENT_DESKTOP=none QT_QPA_PLATFORM=offscreen
export GSETTINGS_BACKEND=memory MATRIX_DISABLE_HDR=1 AUDIO_MATRIX_CONFIG=$work/matrix.conf
unset DISPLAY WAYLAND_DISPLAY PIPEWIRE_CONFIG_DIR PIPEWIRE_CONFIG_NAME WIREPLUMBER_CONFIG_DIR APPIMAGE
cleanup() {
    local status=$?
    if ((status)); then
        cat ./*.log >&2 || true
        pactl list short sinks >&2 || true
        pactl list short sink-inputs >&2 || true
        pw-link -iol | grep -E 'gain_|[Bb]rowser|bus_stream:playback' >&2 || true
    fi
    jobs -pr | xargs -r kill 2>/dev/null || true
    wait || true
    rm -rf -- "$work"
}
trap cleanup EXIT
mkdir -p config/wireplumber/wireplumber.conf.d data/wireplumber/scripts config/pipewire/pipewire.conf.d config/LocalAudio bin
export PATH="$work/bin:$PATH"
printf '#!/bin/sh\necho "$*" >>"$HOME/services.log"\nexit 1\n' >bin/systemctl
chmod +x bin/systemctl
cp "$root/routing/90-discord-a2.conf" config/wireplumber/wireplumber.conf.d/
cp "$root/routing/discord-a2.lua" data/wireplumber/scripts/
cat >config/wireplumber/wireplumber.conf.d/99-test.conf <<'CONF'
wireplumber.profiles = {
  main = { hardware.audio = disabled hardware.bluetooth = disabled hardware.video-capture = disabled }
}
CONF
cat >config/pipewire/pipewire.conf.d/99-test.conf <<'CONF'
context.objects = [
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = alsa_output.a0
      media.class = Audio/Sink audio.position = [ FL FR ] priority.session = 500 } }
]
CONF
cat >config/LocalAudio/layout.json <<'CONF'
{"version":1,"a1":false,"a2":true,"buses":[
   {"id":"game","name":"Game","slot":0,"icon":"Game"},
   {"id":"chat","name":"Chat","slot":1,"icon":"Chat"},
   {"id":"media","name":"Media","slot":2,"icon":"Music"},
   {"id":"aux","name":"Aux","slot":3,"icon":"Waveform"}],
 "rules":[
   {"id":"browser","app":"Browser","bus":"media","mode":"keep"},
   {"id":"private","app":"Browser","title":"Call","bus":"aux","mode":"normalize","value":-23}]}
CONF
printf '[bus_game_stream_in]\nrouteMuted=true\n[bus_chat_stream_in]\nrouteMuted=true\n[bus_media_stream_in]\nrouteMuted=false\n' >config/LocalAudio/Mixer.ini
printf '[General]\nshareVisualSamples=true\n' >config/LocalAudio/Display.conf
"$helper" make-config "$root/matrix.conf" "$AUDIO_MATRIX_CONFIG"
sed -i 's/alsa_output.audio_matrix_unassigned_a/alsa_output.a/g' matrix.conf
await_condition() {
    local attempt
    for ((attempt=0; attempt<140; ++attempt)); do
        if "$@" 2>/dev/null; then return; fi
        sleep .04
    done
    echo "Timed out waiting for $*" >&2
    return 1
}
port() { pw-link -io | grep -Fx "$1" >/dev/null; }
enough() { [[ -f $1 ]] && (( $(stat -c %s "$1") > $2 )); }
pipewire >pipewire.log 2>&1 &
await_condition test -S "$work/pipewire-0"
wireplumber >wireplumber.log 2>&1 &
pipewire-pulse >pulse.log 2>&1 &
await_condition port alsa_output.a0:playback_FL
"$helper" graph-service "$root/10-channels.conf" "$AUDIO_MATRIX_CONFIG" >graph.log 2>&1 &
await_condition test -S "$work/audio-matrix-graph-v7.sock"
"$helper" defaults --saved-only >defaults.log 2>&1 &
await_condition port bus_chat:playback_FL
await_condition port bus_media_stream_in:input_FL
await_condition pactl get-sink-volume bus_game >/dev/null
pactl set-sink-volume bus_game 100%
raw=(--raw --latency-msec=30 --rate=48000 --format=float32le --channels=2 --channel-map=front-left,front-right)
parec "${raw[@]}" -d bus_stream.monitor >shared.pcm 2>shared.log &
recorder=$!
await_condition enough shared.pcm 20000
# Change the title of one live PulseAudio stream. Reopening pacat would
# create another stream and fail to exercise the consent check.
python3 - >browser.log 2>&1 <<'PY' &
from ctypes import *
from pathlib import Path
import array, math, time
pulse=CDLL("libpulse.so.0")
def fn(name, result, *args):
    f=getattr(pulse,"pa_"+name)
    f.argtypes=args
    f.restype=result
    return f
P=c_void_p
loop=fn("mainloop_new",P)()
api=fn("mainloop_get_api",P,P)(loop)
poll=fn("mainloop_iterate",c_int,P,c_int,P)
ctx=fn("context_new",P,P,c_char_p)(api,b"Browser")
assert fn("context_connect",c_int,P,c_char_p,c_int,P)(ctx,None,0,None)==0
def tick():
    assert poll(loop,0,None)>=0
    time.sleep(.002)
def wait(name,item,ready):
    state=fn(name,c_int,P)
    while state(item)!=ready:
        assert state(item)<ready
        tick()
wait("context_get_state",ctx,4)
class Spec(Structure):
    _fields_=[("format",c_int),("rate",c_uint),("channels",c_uint8)]
spec=Spec(5,48000,2)
s=fn("stream_new",P,P,c_char_p,P,P)(ctx,b"Playback",byref(spec),None)
assert fn("stream_connect_playback",c_int,P,c_char_p,P,c_int,P,P)(s,None,None,0,None,None)==0
wait("stream_get_state",s,2)
space=fn("stream_writable_size",c_size_t,P)
write=fn("stream_write",c_int,P,c_char_p,c_size_t,P,c_int64,c_int)
sound=array.array("f",(.03*math.sin(2*math.pi*i/48) for i in range(480) for channel in range(2))).tobytes()
changed=False
while True:
    tick()
    if not changed and Path("rename").exists():
        operation=fn("stream_set_name",P,P,c_char_p,P,P)(s,b"Private Call",None,None)
        assert operation
        fn("operation_unref",None,P)(operation)
        changed=1
    if changed==1 and Path("music").exists():
        operation=fn("stream_set_name",P,P,c_char_p,P,P)(s,b"Music",None,None)
        assert operation
        fn("operation_unref",None,P)(operation)
        changed=2
    while len(sound)<=space(s)<2**30:
        assert write(s,sound,len(sound),None,0,0)==0
PY
browser=$!
route() {
    pactl -f json list sink-inputs >apps.json
    pactl -f json list sinks >sinks.json
    python3 - "$1" "$2" <<'PY'
import json, sys, pathlib
app=next(a for a in json.load(open("apps.json")) if a["properties"].get("application.name")=="Browser")
assert app["properties"]["media.name"]==sys.argv[1]
sink=next(s["name"] for s in json.load(open("sinks.json")) if s["index"]==app["sink"])
if sys.argv[2]=="initial":
    assert sink=="bus_aux"
elif sys.argv[2]=="processed":
    assert sink.startswith("matrix_gain_")
    pathlib.Path("effect").write_text(sink)
else:
    assert sink==pathlib.Path("effect").read_text()
PY
}
await_condition route Playback initial
"$panel" --background >panel.log 2>&1 &
controller=$!
await_condition test -S "$work/audio-matrix-panel"
sleep 1.5
route Playback initial
echo "After 1.5 seconds the unnamed browser stream is still private on Aux."
touch rename
await_condition route 'Private Call' processed
has_effect_link() {
    pw-link -il | awk -v source="$(cat effect)_out:output_FL" -v dst="bus_$1:playback_FL" '
        /^[^ ]/ { target=$1 }
        target==dst && $1=="|<-" && $2==source { found=1 }
        END { exit !found }'
}
await_condition has_effect_link aux
"$panel" --action bus.game.gain.down
volume_changed() {
    pactl -f json list sinks | python3 -c '
import json,math,sys
sinks={s["name"]:s for s in json.load(sys.stdin)}
for name,db in [("bus_game",-1.),("bus_chat",0.)]:
    assert all(abs(60*math.log10(c["value"]/65536)-db)<.03 for c in sinks[name]["volume"].values())
'
}
await_condition volume_changed
# Fast strips only attach when the window is visible. The passive output
# meters and normalizer must stay active in the background.
await_condition port matrix_meter_A2_level:meter_FL
pw-dump | python3 -c '
import json,sys
names={n["info"]["props"].get("node.name") for n in json.load(sys.stdin) if n["type"].endswith(":Node")}
assert "matrix_meter_A2_level" in names and "matrix_meter_bus_game" not in names, names
'

# The private controller has never shown a window. A new local client must
# still be able to start the Aux monitor and receive the browser's signal.
python3 - <<'PY'
import array, json, socket, struct, time
with socket.socket(socket.AF_UNIX) as client:
    client.settimeout(2)
    client.connect("audio-matrix-visuals-v1.sock")
    client.sendall(b'{"op":"subscribe","version":1,"source":"aux","feeds":["levels","pcm"]}\n')
    stream = client.makefile("rb")
    deadline = time.monotonic() + 5
    next_sample = None
    consecutive = 0
    while time.monotonic() < deadline:
        size, = struct.unpack("<I", stream.read(4))
        header = json.loads(stream.read(size))
        assert "error" not in header, header
        data = array.array("f", stream.read(header["bytes"]))
        assert len(data) == 2 * header["frames"]
        if not data:
            continue
        if header["gap"] or header["first"] != next_sample:
            consecutive = 0
        next_sample = header["first"] + header["frames"]
        if header["level"] > 0 and max(data) > .001:
            consecutive += 1
            if consecutive == 5:
                break
        else:
            consecutive = 0
    assert consecutive == 5, "No continuous Aux audio on the background visual socket"
PY

parec "${raw[@]}" -d bus_aux.monitor >aux.pcm 2>aux.log &
aux_recorder=$!
await_condition enough aux.pcm 1300000
kill "$aux_recorder"
wait "$aux_recorder" || true
parec "${raw[@]}" -d bus_chat.monitor >chat.pcm 2>chat.log &
chat_recorder=$!
await_condition enough chat.pcm 100000
kill -0 "$controller"
route 'Private Call' kept
printf 'Active normalized route before delete: %s -> Aux\n' "$(cat effect)"
python3 - <<'PY' >replacement.json
import json
obj=json.load(open("config/LocalAudio/layout.json"))
obj["buses"]=[b for b in obj["buses"] if b["id"]!="aux"]
for rule in obj["rules"]:
    if rule["bus"]=="aux":rule["bus"]="chat"
print(json.dumps(obj))
PY
"$helper" layout-apply "$(cat replacement.json)" chat
if port bus_aux:playback_FL; then echo "Aux still exists" >&2; exit 1; fi
await_condition has_effect_link chat
route 'Private Call' kept
await_condition enough chat.pcm 1700000
has_effect_link chat
route 'Private Call' kept
# The browser default is shared. A newly winning rule must not move
# this live stream without consent while the window is closed.
touch music
await_condition route Music kept
sleep 1.6
route Music kept
has_effect_link chat
volume_changed
kill -0 "$controller"
printf 'Active route after delete: %s -> Chat\n' "$(cat effect)"
kill "$chat_recorder" "$recorder"
wait "$chat_recorder" || true
wait "$recorder" || true
python3 - <<'PY'
import array,math
def read(path):
    x=array.array("f",open(path,"rb").read())
    assert len(x)>300000
    return x
aux=read("aux.pcm")[-48000:]
before=10*math.log10(2*sum(v*v for v in aux)/len(aux))
print("Pre-delete Aux LUFS",before)
assert abs(before+23)<1
chat=read("chat.pcm")[-48000:]
loudness=10*math.log10(2*sum(v*v for v in chat)/len(chat))
print("Normalized private call, LUFS",loudness)
assert abs(loudness+23)<1
print("A2 peak",max(map(abs,read("shared.pcm"))))
assert max(map(abs,read("shared.pcm")))<1e-6, "Private signal reached A2"
PY
# Leave Settings open beyond the command socket's three-second timeout.
# Quitting closes the modal dialog and must not touch the expired socket.
"$panel" --action settings
sleep 3.5
"$panel" --quit
wait "$controller"
test ! -S "$work/audio-matrix-panel"
test ! -s services.log
kill "$browser"
wait "$browser" || true
if grep -E 'runtime check failed|stack traceback|Lua runtime error' wireplumber.log; then exit 1; fi
