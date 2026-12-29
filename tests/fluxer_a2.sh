#!/usr/bin/env bash
# Simulate native Fluxer capture inside a disposable PipeWire session.
set -euo pipefail
for tool in pipewire wireplumber pw-metadata pw-cli pw-dump pw-cat python3; do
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
mkdir -p config/wireplumber/wireplumber.conf.d data/wireplumber/scripts config/pipewire/pipewire.conf.d config/LocalAudio
cp "$root/routing/90-discord-a2.conf" config/wireplumber/wireplumber.conf.d/
cp "$root/routing/discord-a2.lua" data/wireplumber/scripts/
cat >config/wireplumber/wireplumber.conf.d/99-test.conf <<'CONF'
wireplumber.profiles = {
  main = { hardware.audio = disabled hardware.bluetooth = disabled hardware.video-capture = disabled }
}
CONF
cat >config/pipewire/pipewire.conf.d/99-test.conf <<'CONF'
context.objects = [
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = fluxer-direct-capture-1234-1
      media.class = Audio/Sink/Internal node.virtual = true node.hidden = true audio.position = [ FL FR ] } }
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = fluxer-direct-capture-1234-2
      media.class = Audio/Sink/Internal node.virtual = true node.hidden = true audio.position = [ FL FR ] } }
]
CONF
echo '{"version":1,"a2":true}' >config/LocalAudio/layout.json
pipewire >pipewire.log 2>&1 &
for ((i=0; i<100; ++i)); do
    [[ -S "$work/pipewire-0" ]] && break
    sleep .03
done
[[ -S "$work/pipewire-0" ]]
wireplumber >wireplumber.log 2>&1 &

python3 - <<'PY'
import atexit, json, struct, subprocess, time
from pathlib import Path

first, second = ("fluxer-direct-capture-1234-" + n for n in ("1", "2"))
a2 = "bus_stream"
# Only A2 has positive samples. Any negative frame reveals a native or mic leak.
mix, native, other, mic = (.125, .25), (-.5, -.25), (-.25, -.5), (-.75, -.75)
processes = []

@atexit.register
def cleanup():
    for p in processes:
        if p.poll() is None:
            p.terminate()
        p.wait(timeout=2)

def wait_for(check, description):
    deadline = time.monotonic() + 4
    while not check():
        if time.monotonic() >= deadline:
            raise AssertionError(f"Timeout waiting for {description}: {graph()}")
        time.sleep(.03)

def graph():
    objects = json.loads(subprocess.check_output(["pw-dump"]))
    nodes = {o["id"]: o["info"]["props"] for o in objects if o["type"].endswith(":Node")}
    names = {i: p["node.name"] for i, p in nodes.items()}
    incoming = {name: [] for name in names.values()}
    for o in objects:
        if o["type"].endswith(":Link"):
            link = o["info"]
            incoming[names[link["input-node-id"]]].append(names[link["output-node-id"]])
    # No direct routes into Fluxer's pooled sinks, even when a reader is idle.
    for name in (first, second):
        assert a2 not in incoming.get(name, []), incoming
    assert sum(a2 in inputs for dest, inputs in incoming.items()
               if dest in (first + "-stream", second + "-stream")) <= 1, incoming
    return {names[i]: (i, p["object.serial"], incoming[names[i]]) for i, p in nodes.items()}

def stream(name, target, props, signal=None):
    args = ["pw-cat", "--raw", "--rate=48000", "--channels=2", "--format=f32", "--latency=256",
            "--target", target, "-P", "{ node.name=" + name + " " + props + " }"]
    path = Path(name + ".raw")
    with open(name + ".log", "ab") as log:
        if signal:
            path.write_bytes(struct.pack("ff", *signal) * (48000 * 30))
            with path.open("rb") as source:
                p = subprocess.Popen(args + ["--playback", "-"], stdin=source, stderr=log)
        else:
            with path.open("wb") as sink:
                p = subprocess.Popen(args + ["--record", "-"], stdout=sink, stderr=log)
    processes.append(p)
    return p

def create_a2():
    subprocess.run(["pw-cli", "create-node", "adapter",
                    "{ factory.name=support.null-audio-sink node.name=bus_stream media.class=Audio/Sink "
                    "object.linger=true audio.position=[ FL FR ] monitor.channel-volumes=true }"], check=True)
    wait_for(lambda: a2 in graph(), "A2 sink")
    return stream("mix", a2, "node.dont-fallback=true node.dont-reconnect=true", mix)

def announce(enabled):
    subprocess.run(["pw-metadata", "-n", "default", "0", "audio.matrix.discord.a2",
                    str(enabled).lower(), "Spa:String"], check=True)

def mode(enabled):
    announce(enabled)
    time.sleep(.2)
    path = Path("config/LocalAudio/layout.json")
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps({"version": 1, "a2": enabled}))
    tmp.replace(path)

def route(name, target, signal):
    path = Path(name + ".raw")
    wait_for(lambda: graph().get(name, (None, None, None))[2] == [target, target], f"{target} → {name}")
    # Allow queued frames from the previous source to drain. Require real
    # stereo samples to catch partial links, channel swaps and doubled audio.
    start = path.stat().st_size
    wait_for(lambda: path.stat().st_size - start >= 96000, "fresh samples from " + target)
    frames = list(struct.iter_unpack("ff", path.read_bytes()[-32768:]))
    assert frames.count(signal) > len(frames) // 2, (name, target, frames[-1])
    return graph()[name][1]

fluxer = "application.name=Fluxer application.process.binary=fluxer "
reader = fluxer + "media.name=fluxer-direct-capture stream.capture.sink=true " \
         "node.virtual=true node.hidden=true node.dont-fallback=true node.dont-move=true node.dont-reconnect=true"
wait_for(lambda: b"value:'3'" in subprocess.check_output(
    ["pw-metadata", "-n", "default", "0", "audio.matrix.policy.version"]), "policy")
stream("Chrome", first, "node.dont-fallback=true", native)
stream("app2", second, "node.dont-fallback=true", other)
stream("voice_out", "0", "media.class=Audio/Source priority.session=500", mic)
wait_for(lambda: "voice_out" in graph(), "Voice Mic")
stream("Fluxer", "voice_out", fluxer + "media.name=RecordStream")
voice = route("Fluxer", "voice_out", mic)
# A similarly named ordinary monitor must keep capturing its selected app.
preview = first + "-stream-preview"
stream(preview, first, reader)
route(preview, first, native)

# Start with A2 absent. The live reader must stay disconnected until A2
# arrives, even with an audible native source and a working default mic.
name = first + "-stream"
capture = stream(name, first, reader)
wait_for(lambda: name in graph(), "screen reader")
serial = graph()[name][1]
props = next(o["info"]["props"] for o in json.loads(subprocess.check_output(["pw-dump"]))
             if o["type"].endswith(":Node") and o["info"]["props"]["node.name"] == name)
assert props["media.name"] == "fluxer-direct-capture" and props["stream.capture.sink"], props
assert props["node.dont-move"] and props["node.dont-reconnect"], props
time.sleep(.2)
assert not graph()[name][2], graph()
player = create_a2()
assert route(name, a2, mix) == serial
# Verify the actual monitor follows A2 output volume and mute.
def set_mix(props, expected):
    subprocess.run(["pw-cli", "set-param", str(graph()[a2][0]), "Props", props], check=True)
    assert route(name, a2, expected) == serial
    assert graph()["Fluxer"][1:] == (voice, ["voice_out", "voice_out"])
set_mix("{ channelVolumes = [ 0.5 0.5 ] }", (.0625, .125))
set_mix("{ mute = true }", (0., 0.))
set_mix("{ mute = false channelVolumes = [ 1.0 1.0 ] }", mix)
peer = second + "-stream"
overlap = stream(peer, second, reader)
newest = route(peer, a2, mix)
def standby():
    assert graph()[name][1:] == (serial, []), graph()
standby()
# The host publishes a tentative mode before committing the layout. A failed
# disable followed by rollback must never release native audio, even briefly.
announce(False)
assert route(peer, a2, mix) == newest
standby()
announce(True)
route(peer, a2, mix)
for file in (name, peer):
    assert all(min(pair) >= 0 for pair in struct.iter_unpack("ff", Path(file + ".raw").read_bytes())), file

# Change only layout and metadata. No reader is restarted or re-created.
for enabled in (False, True, False, True):
    mode(enabled)
    assert route(peer, a2 if enabled else second, mix if enabled else other) == newest
    if enabled:
        standby()
    else:
        assert route(name, first, native) == serial
    assert graph()["Fluxer"][1:] == (voice, ["voice_out", "voice_out"])

# Losing A2 must never trigger a fallback to native audio or Voice Mic.
player.terminate()
player.wait(timeout=2)
subprocess.run(["pw-cli", "destroy", str(graph()[a2][0])], check=True)
wait_for(lambda: a2 not in graph(), "removed sink")
time.sleep(.2)
for file in (name, peer):
    assert graph()[file][2] == []
create_a2()
assert route(peer, a2, mix) == newest
standby()
# Closing the newer share lets the original reader resume. Its private
# sink still receives Chrome but no native frames can reach A2.
overlap.terminate()
overlap.wait(timeout=2)
assert route(name, a2, mix) == serial
assert "Chrome" in graph()[first][2]

# None removes the reader, not the pooled sinks. Reusing a sink for a new
# share with A2 disabled must restore the native source.
capture.terminate()
capture.wait(timeout=2)
wait_for(lambda: not {name, peer}.intersection(graph()), "stopped readers")
mode(False)
stream(name, first, reader)
assert route(name, first, native) != serial
assert route("Fluxer", "voice_out", mic) == voice
PY
if grep -E 'runtime check failed|stack traceback|Lua runtime error' wireplumber.log; then exit 1; fi
