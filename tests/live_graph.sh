#!/usr/bin/env bash
# Disposable session, no host hardware, session bus, saved routes or services.
set -euo pipefail
for tool in pipewire pipewire-pulse wireplumber pw-link pw-metadata pw-cat pw-dump pw-cli pactl pacat parec python3; do
    command -v "$tool" >/dev/null || { echo "Missing $tool"; exit 77; }
done
if ! version=$(LC_ALL=C wireplumber --version 2>&1) ||
   [[ ! $version =~ ([0-9]+)\.([0-9]+)\.([0-9]+) ]] ||
   (( BASH_REMATCH[1] == 0 && BASH_REMATCH[2] < 5 )); then
    echo "The isolated policy test requires WirePlumber 0.5 or later."
    exit 77
fi
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
helper=$(realpath "$1")
export LADSPA_PATH
LADSPA_PATH=$(dirname "$(realpath "$2")")
work=$(mktemp -d)
cleanup() {
    local status=$?
    if ((status)); then cat "$work"/*.log >&2 || true; fi
    jobs -pr | xargs -r kill 2>/dev/null || true
    wait || true
    rm -rf -- "$work"
}
trap cleanup EXIT
trap 'echo "Failure on line $LINENO: $BASH_COMMAND" >&2' ERR
cd "$work"
export HOME=$work XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data XDG_STATE_HOME=$work/state
export XDG_RUNTIME_DIR=$work PIPEWIRE_RUNTIME_DIR=$work PIPEWIRE_REMOTE=pipewire-0
export PULSE_SERVER=unix:$work/pulse/native DBUS_SESSION_BUS_ADDRESS=unix:path=$work/no-session
export AUDIO_MATRIX_CONFIG=$work/matrix.conf
unset DISPLAY WAYLAND_DISPLAY PIPEWIRE_CONFIG_DIR PIPEWIRE_CONFIG_NAME WIREPLUMBER_CONFIG_DIR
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
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = alsa_output.a1
      media.class = Audio/Sink audio.position = [ FL FR ] priority.session = 500 } }
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = fluxer-direct-capture-101-1
      media.class = Audio/Sink/Internal node.virtual = true audio.position = [ FL FR ] } }
]
CONF
"$helper" make-config "$root/matrix.conf" "$AUDIO_MATRIX_CONFIG"
sed -i -E 's/alsa_output.audio_matrix_unassigned_a/alsa_output.a/g;s/"node.name": "voice_in"/"node.autoconnect": false, "adapter.auto-port-config": {"mode":"dsp","position":"preserve"}, "node.name": "voice_in"/;s/matrix_voice_disconnected/alsa_input.fixture/g;s/"(noise|gate|compress|limit)": 1/"\1": 0/g' matrix.conf
printf '[bus_game_stream_in]\nrouteMuted=true\n' >config/LocalAudio/Mixer.ini

await_condition() {
    local attempt
    for ((attempt=0; attempt<150; ++attempt)); do
        if "$@" 2>/dev/null; then return; fi
        sleep 0.03
    done
    echo "Timed out waiting for $*" >&2
    pw-link -iol >&2 || true
    return 1
}
has_port() { pw-link -io | grep -Fx "$1" >/dev/null; }
has_link() { pw-link -ol | grep -F -- "|-> $1" >/dev/null; }
has_samples() { [[ -f $1 ]] && (( $(stat -c %s "$1") > 96000 )); }
pipewire >pipewire.log 2>&1 &
await_condition test -S "$work/pipewire-0"
wireplumber >wireplumber.log 2>&1 &
pipewire-pulse >pulse.log 2>&1 &
await_condition has_port alsa_output.a0:playback_FL
if [[ ${3:-} == mic-insert ]]; then
    source "$root/tests/mic_insert.sh"
    exit 0
fi
# Drop a send and individual sink ports during the graph host's initial
# verification, before its event loop runs. Only the host sees this wrapper.
mkdir fault
export REAL_DUMP
REAL_DUMP=$(command -v pw-dump)
cat >fault/pw-dump <<'PY'
#!/usr/bin/env python3
import json, os, subprocess, sys, time
from pathlib import Path
check = sys.argv[1:] == ["--check-repair"]
if not check and os.path.exists("startup-drop"):
    os.execv(os.environ["REAL_DUMP"], ["pw-dump"])

damage = {"bus_chat": {"playback_FC", "playback_RL", "playback_SL", "monitor_FL"},
          "bus_aux": {"monitor_SR"}}
expected = {prefix + ch for prefix in ("playback_", "monitor_") for ch in "FL FR FC LFE RL RR SL SR".split()}

def snapshot():
    objects = json.loads(subprocess.check_output([os.environ["REAL_DUMP"]]))
    nodes = {o["info"]["props"].get("node.name"): o for o in objects if o["type"].endswith(":Node")}
    ports = {}
    for o in objects:
        if o["type"].endswith(":Port"):
            p = o["info"]["props"]
            ports.setdefault(p["node.id"], {})[p["port.name"]] = o["id"]
    return objects, nodes, ports

objects, nodes, ports = snapshot()
# Reproduce the changing link IDs of an effects pipeline with a non-default
# layout order. No EasyEffects installation or real device is needed.
phase = Path("effects-startup")
if not check and "bus_chat" not in nodes:
    objects.extend([
        {"type":"PipeWire:Interface:Node", "info":{"props":{"node.name":"easyeffects_source",
            "client.id":90001, "object.serial":90002}}},
        {"type":"PipeWire:Interface:Metadata", "metadata":[{"subject":0,
            "key":"default.configured.audio.sink", "value":{"name":"bus_media"}}]},
    ])
    if {"voice_out", "bus_media"} <= nodes.keys():
        assert "bus_game" not in nodes and "bus_aux" not in nodes
        count, changed = json.loads(phase.read_text()) if phase.exists() else (0, 0)
        if count < 3:
            count += 1
            phase.write_text(json.dumps([count, time.monotonic()]))
        objects.append({"type":"PipeWire:Interface:Link",
                        "info":{"props":{"client.id":90001, "object.serial":90002 + count}}})
if check:
    with open("startup-drop") as file:
        serials = json.load(file)
    for name in damage:
        assert nodes[name]["info"]["props"]["object.serial"] == serials[name], name
        restored = ports[nodes[name]["id"]]
        assert set(restored) == expected, (name, restored)
elif "bus_game_spdif_in" in nodes:
    count, changed = json.loads(phase.read_text())
    assert count == 3 and time.monotonic() - changed >= .14, "published while effects links were changing"
    # Leave verification pending until both adapters have published their ports.
    if all(name in nodes and set(ports.get(nodes[name]["id"], {})) == expected for name in damage):
        serials = {}
        for name, missing in damage.items():
            serials[name] = nodes[name]["info"]["props"]["object.serial"]
            for port in missing:
                subprocess.run(["pw-cli", "destroy", str(ports[nodes[name]["id"]][port])], check=True)
        subprocess.run(["pw-cli", "destroy", str(nodes["bus_game_spdif_in"]["id"])], check=True)
        _, nodes, ports = snapshot()
        for name, missing in damage.items():
            assert set(ports[nodes[name]["id"]]) == expected - missing, name
        with open("startup-drop", "w") as file:
            json.dump(serials, file)
    print("[]")
else:
    json.dump(objects, sys.stdout)
PY
chmod +x fault/pw-dump
PATH="$work/fault:$PATH" "$helper" graph-service "$root/10-channels.conf" "$AUDIO_MATRIX_CONFIG" >graph.log 2>&1 &
host=$!
await_condition test -S "$work/audio-matrix-graph-v7.sock"
# Check before any player, saved route, or defaults process can repair a sink.
fault/pw-dump --check-repair
# Model the registry snapshot just before PipeWire republishes ports in
# reverse ID order. Keep simulating reuse until the watcher reaches Aux,
# as earlier sends can still be republishing and interrupt the first pass.
mkdir stale
cat >stale/pw-dump <<'SH'
#!/bin/sh
if [ "$#" -gt 0 ] || [ -f stale/used ]; then exec "$REAL_DUMP" "$@"; fi
exec python3 - <<'PY'
import json, os, subprocess, sys
from pathlib import Path
graph = json.loads(subprocess.check_output([os.environ["REAL_DUMP"]]))
send, = [o["id"] for o in graph if o["type"].endswith(":Node") and
         o["info"]["props"].get("node.name") == "bus_aux_spdif_in"]
ports = {o["info"]["props"]["audio.channel"]: o for o in graph
         if o["type"].endswith(":Port") and o["info"]["props"]["node.id"] == send
         and o["info"]["props"].get("port.direction") == "in"}
if any(o["type"].endswith(":Link") and o["info"]["input-node-id"] == send for o in graph):
    Path("stale/used").touch()
elif len(ports) == 8:
    for a, b in (("FL", "SR"), ("FR", "SL"), ("FC", "RR"), ("LFE", "RL")):
        ports[a]["id"], ports[b]["id"] = ports[b]["id"], ports[a]["id"]
    Path("stale/injected").touch()
json.dump(graph, sys.stdout)
PY
SH
chmod +x stale/pw-dump
QT_FORCE_STDERR_LOGGING=1 PATH="$work/stale:$PATH" "$helper" defaults --saved-only >defaults.log 2>&1 &
defaults=$!
await_condition has_link bus_game_maxwell_in:input_FL
await_condition has_link bus_game_spdif_in:input_FL
await_condition has_link bus_media_spdif_in:input_FL
await_condition test -f stale/used
test -f stale/injected
python3 - <<'PY'
import json, subprocess, time
send = "bus_aux_spdif_in"
expected = sorted((ch, ch) for ch in "FL FR FC LFE RL RR SL SR".split())
def check(extra=()):
    for _ in range(80):
        objects = json.loads(subprocess.check_output(["pw-dump"]))
        names = {o["id"]: o["info"]["props"].get("node.name") for o in objects if o["type"].endswith(":Node")}
        ports = {o["id"]: o["info"]["props"].get("audio.channel") for o in objects if o["type"].endswith(":Port")}
        links = [o["info"] for o in objects if o["type"].endswith(":Link")
                 and names.get(o["info"]["output-node-id"]) == "bus_aux"
                 and names.get(o["info"]["input-node-id"]) == send]
        actual = sorted((ports[l["output-port-id"]], ports[l["input-port-id"]]) for l in links)
        if actual == sorted(expected + list(extra)):
            if not extra:
                assert all(l["props"]["link.passive"] and l["props"]["audio.matrix.send"] == send for l in links)
            return
        time.sleep(.05)
    raise AssertionError(("crossed Aux send", actual))
check()
# A later registry event must repair a marked stray even when all eight
# correct channels already exist, without deleting a manual patch.
manual = ["bus_aux:monitor_FR", send + ":input_SL"]
subprocess.run(["pw-link", "-P", *manual], check=True)
subprocess.run(["pw-link", "-P", "-p", json.dumps({"audio.matrix.send": send}),
                "bus_aux:monitor_FL", send + ":input_SR"], check=True)
check([("FR", "SL")])
subprocess.run(["pw-link", "-d", *manual], check=True)
PY
# Losing an output after startup must replace only that pair. Drop a
# muted stream send too and check that it stays disconnected.
python3 - <<'PY'
import json, subprocess, time
def graph():
    result = {}
    for item in json.loads(subprocess.check_output(["pw-dump"])):
        if not item["type"].endswith(":Node"): continue
        props = item["info"]["props"]
        name = props.get("node.name", "")
        if name.startswith(("bus_", "voice_")):
            assert name not in result, name
            result[name] = item["id"], props["object.serial"]
    return result
before = graph()
lost = {prefix + end for prefix in ("bus_media_spdif_", "bus_game_stream_") for end in ("in", "out")}
for name in ("bus_media_spdif_out", "bus_game_stream_in"):
    subprocess.run(["pw-cli", "destroy", str(before[name][0])], check=True)
for _ in range(60):
    time.sleep(.04)
    after = graph()
    if before.keys() == after.keys() and all(before[k][1] != after[k][1] for k in lost):
        break
else:
    raise AssertionError(("missing or unchanged sends", {k: after.get(k) for k in lost}))
assert all(before[k] == after[k] for k in before.keys() - lost)
PY
await_condition has_link bus_media_spdif_in:input_FL
if has_link bus_game_stream_in:input_FL; then exit 1; fi

# Older matrix.conf files omit both voice gate controls. Check the graph
# defaults and the same live parameters used by the Mic tab before streaming.
voice_gate_settings() {
    pw-cli enum-params voice_in Props | awk -v enabled="$1" -v threshold="$2" '
        /"mic:vad"/ { getline; gate = ($1 == "Float" && $2 == enabled) }
        /"mic:vadThreshold"/ { getline; level = ($1 == "Float" && $2 == threshold) }
        END { exit !(gate && level) }'
}
await_condition voice_gate_settings 0 95
pw-cli set-param voice_in Props '{ params = [ "mic:vad" 1.0 "mic:vadThreshold" 82.0 ] }' >/dev/null
await_condition voice_gate_settings 1 82
pw-cli set-param voice_in Props '{ params = [ "mic:vadThreshold" 99.0 ] }' >/dev/null
await_condition voice_gate_settings 1 99
pw-cli set-param voice_in Props '{ params = [ "mic:vad" 0.0 ] }' >/dev/null
await_condition voice_gate_settings 0 99

python3 - <<'PY'
import array, json
def bus(i,name,icon,slot):
    return dict(id=i,name=name,icon=icon,color="",slot=slot)
layout=dict(version=1,buses=[bus("game","Game","Game",0),bus("chat","Chat","Chat",1),
            bus("media","Media","Music",2),bus("aux","Aux","Waveform",3)],a1=True,a2=True)
def save(file):
    with open(file,"w") as target: json.dump(layout,target)
save("base")
layout['buses'][2]['name']='Music'
layout['buses'].append(bus('x12345678abcd','Alerts','Alerts',4))
layout['rules']=[dict(app="Probe",bus="game"),dict(app="Probe",title="meet",bus="aux"),
    dict(app="probe",binary="PACAT",title="team meet",bus="chat"),
    dict(app="probe",binary="pacat",title="team meet",bus="game"),
    dict(app="Browser",bus="media"),dict(app="Browser",title="Call",bus="chat"),
    dict(app="Private",bus="game"),dict(app="Private",title="Call",bus="chat"),
    dict(title="probe only",bus="chat")]
save("extra")
layout.update(a1=False,a2=False)
save("off")
layout['buses'].append(bus('x000000000001','One','Browser',5))
layout['buses'].append(bus('x000000000002','Two','Waveform',6))
save("conflict")
# Non-zero, distinct ramps with a long period expose missing and repeated
# blocks. The input contains no silences for a monitor restart to hide in.
for file,sign in (("speaker",1),("mic",-1)):
    with open(file+".raw","wb") as out:
        (array.array('f',(sign*(0.125+(i%32749)/131072) for i in range(32749)))*50).tofile(out)
PY
raw=(--raw --format f32 --rate 48000 --channels 1 --channel-map MONO --target 0)
props() { printf '{ node.name = %s adapter.auto-port-config = { mode = dsp position = preserve } }' "$1"; }
start_mic() {
    pw-cat -p "${raw[@]}" -P '{ node.name = alsa_input.fixture media.class = Audio/Source
        adapter.auto-port-config = { mode = dsp position = preserve } }' mic.raw >mic.log 2>&1 &
    mic_player=$!
}
start_mic
pw-cat -p "${raw[@]}" -P "$(props speaker)" speaker.raw >speaker.log 2>&1 &
await_condition has_port speaker:output_MONO
for name in speaker mic; do
    pw-cat -r "${raw[@]}" -P "$(props "${name}_rec")" "$name.pcm" >"$name-rec.log" 2>&1 &
    await_condition has_port "${name}_rec:input_MONO"
done
await_condition has_port voice_in:input_MONO
await_condition has_port voice_out:capture_MONO
await_condition has_port alsa_output.a0:monitor_FL
# Let the watcher establish and cache a saved Voice Mic route to the
# recorder, just as it would for an existing voice call.
"$helper" nodes snapshot | python3 -c '
import json,sys
keys={n["node"]:n["key"] for n in json.load(sys.stdin)["nodes"]}
json.dump([dict(source=keys["voice_out"],target=keys["mic_rec"],connected=True)],sys.stdout)
' >recorder.json
mv recorder.json config/LocalAudio/Nodes.json
pw-link speaker:output_MONO bus_game:playback_FL
pw-link alsa_output.a0:monitor_FL speaker_rec:input_MONO
await_condition has_link mic_rec:input_MONO
await_condition has_link voice_in:input_MONO
await_condition has_samples speaker.pcm
await_condition has_samples mic.pcm
audible() {
    local offset=${2:-0} bytes
    bytes=$(stat -c %s "$1") || return 1
    (( bytes > offset )) && ! cmp -s -i "$offset:0" -n "$((bytes-offset))" "$1" /dev/zero
}
await_condition audible mic.pcm
# Lose only the cable. The same ports must resume passing real samples.
recorder_ports() { pw-link -ioI | grep -E ' (voice_out:capture_MONO|mic_rec:input_MONO)$' | sort; }
ports=$(recorder_ports)
pw-link -d voice_out:capture_MONO mic_rec:input_MONO
await_condition has_link mic_rec:input_MONO
await_condition grep -q 'mic-recovery event=recorder-linked' defaults.log
[[ $(recorder_ports) == "$ports" ]]
await_condition audible mic.pcm "$(stat -c %s mic.pcm)"
await_condition audible speaker.pcm
# The defaults watcher must restore the named mic without replacing the
# recorder or the app-facing devices. Leave a different mic available.
pw-dump >connected
pw-cat -p "${raw[@]}" -P '{ node.name = alsa_input.webcam media.class = Audio/Source }' speaker.raw >webcam.log 2>&1 &
await_condition has_port alsa_input.webcam:capture_MONO
mic_silent() {
    local bytes
    bytes=$(stat -c %s mic.pcm)
    (( bytes > $1 + 96000 )) && cmp -s -i "$((bytes-16384)):0" -n 16384 mic.pcm /dev/zero
}
for muted in 0 1; do
    pactl set-source-mute voice_out "$muted"
    kill "$mic_player"
    wait "$mic_player" || true
    await_condition mic_silent "$(stat -c %s mic.pcm)"
    if has_link voice_in:input_MONO; then exit 1; fi
    start_mic
    await_condition has_link voice_in:input_MONO
    if ((muted)); then
        await_condition mic_silent "$(stat -c %s mic.pcm)"
        pactl set-source-mute voice_out 0
    fi
    await_condition audible mic.pcm "$(stat -c %s mic.pcm)"
done
# A lost link can leave both original ports present. No new port event
# will arrive to rescue the still-open recording.
pw-link -d alsa_input.fixture:capture_MONO voice_in:input_MONO
await_condition has_link voice_in:input_MONO
await_condition grep -q 'mic-recovery event=linked .*trigger=port-returned' defaults.log
await_condition audible mic.pcm "$(stat -c %s mic.pcm)"
await_condition audible speaker.pcm "$(stat -c %s speaker.pcm)"
sleep .15
pw-dump >before
stat -c %s speaker.pcm mic.pcm >offsets
"$helper" layout-apply "$(cat extra)"
await_condition has_link bus_x12345678abcd_maxwell_in:input_FL
if has_link bus_x12345678abcd_stream_in:input_FL; then exit 1; fi
pactl -f json list sinks | python3 -c 'import json,sys; assert any(s["name"]=="bus_media" and s["description"]=="Music" for s in json.load(sys.stdin))'
# The initial routing hook chooses the most specific match before
# WirePlumber can choose a default. Explicit destinations still win.
routed() {
    pactl -f json list sink-inputs >inputs.json
    pactl -f json list sinks >sinks.json
    python3 - "$1" "$2" <<'PY'
import sys,json
sinks={s["name"]:s["index"] for s in json.load(open("sinks.json"))}
assert any(str(v["properties"].get("application.process.id"))==sys.argv[1] and
           v["sink"]==sinks[sys.argv[2]] for v in json.load(open("inputs.json")))
PY
}
pacat --playback --client-name=probe --stream-name='Team meeting' </dev/zero &
rule_player=$!
pacat --playback --client-name=probe --stream-name='Team meeting' -d bus_x12345678abcd </dev/zero &
moving_player=$!
await_condition routed "$rule_player" bus_chat
await_condition routed "$moving_player" bus_x12345678abcd
# A foreign sink collides with the second new channel only after the first
# has been staged. The service must undo just the staged work.
pactl load-module module-null-sink sink_name=bus_x000000000002 >/dev/null
cp config/LocalAudio/layout.json saved
if "$helper" layout-apply "$(cat conflict)" >failure.log 2>&1; then exit 1; fi
grep -F 'already in use' failure.log
cmp saved config/LocalAudio/layout.json
if has_port bus_x000000000001:playback_FL; then exit 1; fi
has_port bus_x000000000002:playback_FL
has_port bus_stream:playback_FL
# One Fluxer share survives the graph service retiring and recreating A2.
native=fluxer-direct-capture-101-1
pw-cat --record --raw --rate 48000 --format f32 --channels 2 --target "$native" \
    -P "{ node.name=$native-stream media.name=fluxer-direct-capture stream.capture.sink=true
          node.dont-move=true node.dont-reconnect=true node.dont-fallback=true }" - >/dev/null &
reader=$!
fluxer_monitor() {
    kill -0 "$reader" && pw-dump | python3 -c '
import json,sys
graph=json.load(sys.stdin)
names={o["id"]:o["info"]["props"].get("node.name") for o in graph if o["type"].endswith(":Node")}
sources=[names[o["info"]["output-node-id"]] for o in graph if o["type"].endswith(":Link")
         and names[o["info"]["input-node-id"]]==sys.argv[1]]
assert sources==[sys.argv[2]]*2,sources
' "$native-stream" "$1"
}
await_condition fluxer_monitor bus_stream
"$helper" layout-apply "$(cat off)"
await_condition fluxer_monitor "$native"
policy_mode() { pw-metadata -n default 0 audio.matrix.discord.a2 | grep -F "value:'$1'"; }
await_condition policy_mode false
pw-dump >disabled
# A2 opt-out keeps the normal app fallback even when the title is missing.
pacat --playback --client-name=Browser --stream-name=Playback </dev/zero &
browser=$!
await_condition routed "$browser" bus_media
kill "$browser"
wait "$browser" || true
# A new share made while A2 is disabled must not be silently retargeted.
parec --client-name=discord_capture -d bus_chat.monitor >share.pcm &
capture=$!
await_condition has_samples share.pcm
if "$helper" layout-apply "$(cat extra)" >busy.log 2>&1; then exit 1; fi
grep -F 'active Discord screen share' busy.log
if has_port bus_stream:playback_FL; then exit 1; fi
kill "$capture"
wait "$capture" || true
"$helper" layout-apply "$(cat extra)"
await_condition fluxer_monitor bus_stream
kill "$reader"
wait "$reader" || true
await_condition has_link bus_game_spdif_in:input_FL
await_condition policy_mode true
if "$helper" layout-apply "$(cat base)" media >denied.log 2>&1; then exit 1; fi
grep -F 'Confirm' denied.log
"$helper" layout-apply "$(cat base)" chat
sleep .4
await_condition routed "$moving_player" bus_chat
await_condition routed "$rule_player" bus_chat
pw-dump >after
kill -0 "$host"
test ! -s services.log
if grep -E "runtime check failed|stack traceback|Lua runtime error" wireplumber.log; then exit 1; fi
python3 - <<'PY'
import array,json
def graph(file):
    return {n["info"]["props"].get("node.name"):n["info"]["props"]["object.serial"]
            for n in json.load(open(file)) if n["type"].endswith(":Node")}
before,off,after=map(graph,("before","disabled","after"))
connected=graph("connected")
for key in ("voice_in","voice_out","bus_chat","bus_game","speaker","speaker_rec","mic_rec"):
    assert connected[key]==before[key],key
assert connected["alsa_input.fixture"] != before["alsa_input.fixture"]
for key in ("bus_game","voice_in","voice_out","bus_game_maxwell_in","bus_game_maxwell_out"):
    assert before[key]==off[key]==after[key],key
assert not any("_spdif_" in key or "_stream_" in key or key=="bus_stream" for key in off if key)
assert "bus_x12345678abcd" not in after
assert "bus_stream" in after
for (name,sign),offset in zip((("speaker",1),("mic",-1)),map(int,open("offsets"))):
    data=array.array('f')
    with open(name+".pcm","rb") as stream:
        stream.seek(offset)
        data.frombytes(stream.read())
    assert len(data)>12000,(name,len(data))
    # Same 48 kHz clock. The only reverse step in the sequence is wrap.
    errors=[i for i,(x,y) in enumerate(zip(data,data[1:]))
            if abs((y-x)*sign*131072-1)>.1 and abs((y-x)*sign*131072+32748)>.1]
    print(name,len(data),"samples,",len(errors),"discontinuities",data[:4])
    assert not errors,(name,errors[:10])
PY
# Route a real signal on its first cycle with Media as the system default.
# Media is shared, Chat is private. Stop the routing helper to prove this
# decision works before Pulse subscriptions or UI callbacks can run.
"$helper" layout-apply "$(cat extra)"
await_condition has_link bus_media_stream_in:input_FL
pactl set-default-sink bus_media
kill "$defaults"
wait "$defaults" || true
parec -d bus_stream.monitor --format=float32le --rate=48000 --channels=2 --latency-msec=20 >release.pcm &
share=$!
parec -d bus_chat.monitor --format=float32le --rate=48000 --channels=2 --latency-msec=20 >private.pcm &
await_condition has_samples release.pcm
await_condition has_samples private.pcm
# Fluxer can start several players, only some with a requested output. The
# first samples from the unassigned player must stay off the shared default.
fluxer=(pacat --playback --client-name=Fluxer --property=application.process.binary=fluxer --stream-name=Playback)
offset=$(stat -c %s private.pcm)
"${fluxer[@]}" --format=float32le --rate=48000 --channels=1 --latency-msec=60 <speaker.raw &
unassigned=$!
"${fluxer[@]}" -d bus_aux </dev/zero &
assigned=$!
await_condition routed "$unassigned" bus_chat
await_condition routed "$assigned" bus_aux
await_condition audible private.pcm "$offset"
kill "$unassigned" "$assigned"
wait "$unassigned" "$assigned" || true
# Browser calls may start before their title is published. Verify the first
# samples, including generic names, with no panel to rescue a wrong decision.
for title in Playback ' Audio Stream ' '' 'Team Call'; do
    offset=$(stat -c %s private.pcm)
    pacat --playback --client-name=Browser --stream-name="$title" --format=float32le \
        --rate=48000 --channels=1 --latency-msec=60 <speaker.raw &
    browser=$!
    await_condition routed "$browser" bus_chat
    await_condition audible private.pcm "$offset"
    sleep .12
    kill "$browser"
    wait "$browser" || true
done
# Matching a distinct ordinary tab still uses the browser rule. A private
# app fallback stays on the user's chosen channel even with a generic title.
pacat --playback --client-name=Browser --stream-name=Music </dev/zero &
browser=$!
await_condition routed "$browser" bus_media
pacat --playback --client-name=Private --stream-name=Playback </dev/zero &
private_browser=$!
await_condition routed "$private_browser" bus_game
kill "$browser" "$private_browser"
offset=$(stat -c %s private.pcm)
pacat --playback --client-name=meeting --stream-name='Title Probe Only' --format=float32le \
    --rate=48000 --channels=1 --latency-msec=60 <speaker.raw &
meeting=$!
await_condition routed "$meeting" bus_chat
await_condition audible private.pcm "$offset"
sleep .3
cmp -n "$(stat -c %s release.pcm)" release.pcm /dev/zero
index=$(python3 - "$meeting" <<'PY'
import json,sys
print(next(v["index"] for v in json.load(open("inputs.json")) if str(v["properties"].get("application.process.id"))==sys.argv[1]))
PY
)
pactl move-sink-input "$index" bus_media
await_condition routed "$meeting" bus_media
await_condition audible release.pcm
kill "$meeting" "$share"
if grep -E "runtime check failed|stack traceback|Lua runtime error" wireplumber.log; then exit 1; fi

# A damaged 7.1 mixer bus still needs eight direct links when a player
# moves to it. Exercise the actual Nodes edit after the timing checks.
"$helper" defaults --saved-only >defaults.log 2>&1 &
pacat --playback --client-name=Spotify --property=node.name=spotify --property=media.role=Music \
    --device=bus_media --channels=8 --channel-map=front-left,front-right,front-center,lfe,rear-left,rear-right,side-left,side-right \
    </dev/zero >spotify.log 2>&1 &
spotify=$!
await_condition routed "$spotify" bus_media
[[ $PWD == "$work" && $PIPEWIRE_RUNTIME_DIR == "$work" && $PIPEWIRE_REMOTE == pipewire-0 && -S "$work/pipewire-0" ]]
python3 - "$helper" <<'PY'
import json, subprocess, sys, time
helper = sys.argv[1]
channels = "FL FR FC LFE RL RR SL SR".split()
playback = {"playback_" + ch for ch in channels}
sends = set()
for slot, tag in enumerate(("maxwell", "spdif")):
    sends.update((f"bus_aux:monitor_{ch}", f"bus_aux_{tag}_in:input_{ch}") for ch in channels)
    sends.update((f"bus_aux_{tag}_out:output_{ch}", f"alsa_output.a{slot}:playback_{ch}") for ch in ("FL", "FR"))

def graph():
    objects = json.loads(subprocess.check_output(["pw-dump"]))
    nodes = {o["id"]:o["info"]["props"] for o in objects if o["type"].endswith(":Node")}
    names = {i:p.get("node.name", "") for i,p in nodes.items()}
    aux, = [i for i,name in names.items() if name == "bus_aux"]
    player, = [i for i,name in names.items() if name == "spotify"]
    assert nodes[aux].get("audio.matrix.owner") == "audio-matrix"
    ports = {o["id"]:o["info"]["props"] for o in objects if o["type"].endswith(":Port")}
    inputs = {p["port.name"]:i for i,p in ports.items() if p.get("node.id") == aux and p["port.direction"] == "in"}
    endpoints = {i:names.get(p.get("node.id"), "") + ":" + p.get("port.name", "") for i,p in ports.items()}
    links = [(endpoints.get(l["output-port-id"], ""), endpoints.get(l["input-port-id"], ""))
             for l in (o["info"] for o in objects if o["type"].endswith(":Link")) if l["state"] == "active"]
    prefix = "matrix_patch_{}_".format(nodes[player]["object.serial"])
    converters = [n for n in names.values() if n.startswith(prefix)]
    return nodes[aux]["object.serial"], inputs, links, converters

def check_route(target):
    expected = sorted((f"spotify:output_{ch}", f"{target}:playback_{ch}") for ch in channels)
    for _ in range(80):
        serial, inputs, links, converters = graph()
        # Only this player's links must match exactly. Other streams remain active.
        actual = sorted(pair for pair in links if pair[0].startswith("spotify:"))
        missing = sends.difference(links)
        if actual == expected and not converters and not missing:
            return serial, inputs
        time.sleep(.05)
    raise AssertionError((target, actual, converters, missing))

serial, inputs = check_route("bus_media")
assert set(inputs) == playback, inputs
damage = {"playback_FR", "playback_LFE"}
for name in damage:
    subprocess.run(["pw-cli", "destroy", str(inputs[name])], check=True)
damaged, inputs, _, _ = graph()
assert damaged == serial and set(inputs) == playback - damage, inputs

snapshot = json.loads(subprocess.check_output([helper, "nodes", "snapshot"]))
ids = {n["node"]:n["id"] for n in snapshot["nodes"]}
edit = dict(op="edit", source=ids["spotify"], old=ids["bus_media"], target=ids["bus_aux"])
reply = subprocess.run([helper, "nodes", "watch"], input=json.dumps(edit) + "\n",
                       stdout=subprocess.PIPE, text=True, check=True, timeout=12)
result, = [event for event in map(json.loads, reply.stdout.splitlines()) if event["op"] == "result"]
assert not result.get("error"), result
restored, inputs = check_route("bus_aux")
assert restored == serial and set(inputs) == playback, (serial, restored, inputs)

# Damage a saved route while six channels are still in use. Leave it
# occupied beyond the normal retry window, then release just the links.
# Neither endpoint nor any of the remaining ports changes identity.
for channel in ("RL", "SL"):
    # PipeWire can immediately republish a port destroyed while linked.
    subprocess.run(["pw-link", "-d", "spotify:output_" + channel, "bus_aux:playback_" + channel], check=True)
    subprocess.run(["pw-cli", "destroy", str(inputs["playback_" + channel])], check=True)
time.sleep(3)
busy, remaining, links, _ = graph()
assert busy == serial and set(remaining) == playback - {"playback_RL", "playback_SL"}, remaining
for name in remaining:
    pair = ("spotify:output_" + name.split("_")[1], "bus_aux:" + name)
    assert pair in links, pair
    subprocess.run(["pw-link", "-d", *pair], check=True)
restored, inputs = check_route("bus_aux")
assert restored == serial and set(inputs) == playback, (serial, restored, inputs)

# A custom monitor must also block repair, even if every playback port
# disappears. Rebuild only after the recorder releases the monitor.
recorder = subprocess.Popen(["parec", "--property=node.name=aux_recorder", "-d", "bus_aux.monitor"],
                            stdout=subprocess.DEVNULL)
try:
    def recording(links):
        return {pair for pair in links if pair[0].startswith("bus_aux:monitor_") and pair[1].startswith("aux_recorder:")}

    for _ in range(60):
        monitors = recording(graph()[2])
        if monitors:
            break
        time.sleep(.05)
    assert monitors
    for channel in channels:
        subprocess.run(["pw-link", "-d", "spotify:output_" + channel, "bus_aux:playback_" + channel], check=True)
        subprocess.run(["pw-cli", "destroy", str(inputs["playback_" + channel])], check=True)
    time.sleep(1)
    busy, remaining, links, _ = graph()
    assert busy == serial and not remaining and monitors <= recording(links), (remaining, monitors, links)
finally:
    recorder.terminate()
    recorder.wait(timeout=3)
restored, inputs = check_route("bus_aux")
assert restored == serial and set(inputs) == playback, (serial, restored, inputs)
PY
kill "$spotify"
wait "$spotify" || true
