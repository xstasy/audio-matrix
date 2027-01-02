# shellcheck shell=bash
# Sourced only inside the private session set up by live_graph.sh.
[[ -x ${helper:-} && -f ${root:-}/10-channels.conf ]] || exit 77
[[ ${work:-} == "$PWD" && $PIPEWIRE_RUNTIME_DIR == "$work" && $PULSE_SERVER == "unix:$work/pulse/native" ]] || exit 77
start_host() {
    QT_FORCE_STDERR_LOGGING=1 "$helper" graph-service "$root/10-channels.conf" "$AUDIO_MATRIX_CONFIG" >>graph.log 2>&1 &
    host=$!
    await_condition test -S "$work/audio-matrix-graph-v7.sock"
    await_condition has_port bus_chat:playback_FL
}
start_player() {
    local device=(-d bus_chat)
    if [[ ${2:-} == auto ]]; then device=(); fi
    pacat --playback --client-name='Fluxer (Audio Matrix)' --property=application.process.binary=fluxer \
        --property='node.name=Fluxer (Audio Matrix)' --stream-name="$1" "${device[@]}" </dev/zero &
    player=$!
}
# Check actual channel links, including the absence of duplicate playback.
playback() {
    pw-dump >dump.json
    python3 - "$@" <<'PY'
import json, sys
objs = json.load(open("dump.json"))
names = {o["id"]:o["info"]["props"].get("node.name") for o in objs if o["type"].endswith(":Node")}
for name, target, count in [("Fluxer (Audio Matrix)", sys.argv[1], int(sys.argv[2])), ("fluxer-user-42", "bus_chat", int(sys.argv[3]))]:
    players = [i for i in names if names[i] == name]
    assert len(players) == count, (names, name)
    for pid in players:
        outputs = [names.get(link["input-node-id"]) for o in objs if o["type"].endswith(":Link")
                   and (link := o["info"])["output-node-id"] == pid]
        assert outputs == [target] * 8, outputs
PY
}
move_player() {
    python3 - "$helper" "$1" "$2" <<'PY'
import json, subprocess, sys
helper = sys.argv[1]
graph = json.loads(subprocess.check_output([helper, "nodes", "snapshot"]))
ids = {n["node"]:n["id"] for n in graph["nodes"]}
ids[""] = ""
move = dict(op="edit", source=ids["Fluxer (Audio Matrix)"], old=ids[sys.argv[2]], target=ids[sys.argv[3]])
reply = subprocess.run([helper, "nodes", "watch"], input=json.dumps(move) + "\n",
                       stdout=subprocess.PIPE, text=True, check=True, timeout=8)
result, = [event for event in map(json.loads, reply.stdout.splitlines()) if event["op"] == "result"]
assert not result.get("error"), result
PY
}
start_host
start_player Playback
await_condition playback bus_chat 1 0
move_player bus_chat ""
move_player "" bus_media
await_condition playback bus_media 1 0
kill "$player" "$host"
wait "$player" "$host" || true
start_host
"$helper" defaults --saved-only >defaults.log 2>&1 &
start_player Playback
await_condition playback bus_media 1 0
kill "$player"
wait "$player" || true
await_condition playback bus_media 0 0

# Record the same Voice Mic continuously as the players and input chain return.
pactl set-default-source voice_out
python3 - <<'PY'
import array
(array.array("f", [0.25] * 48 + [-0.25] * 48) * 20000).tofile(open("in.raw","wb"))
PY
pw-cat -p --raw --format f32 --rate 48000 --channels 1 --channel-map MONO --target 0 \
    -P '{ node.name = alsa_input.fixture media.class = Audio/Source adapter.auto-port-config = { mode = dsp position = preserve } }' in.raw >mic.log 2>&1 &
await_condition has_port alsa_input.fixture:capture_MONO
pw-link -P alsa_input.fixture:capture_MONO voice_in:input_MONO
parec --client-name=Fluxer --property=node.name=mic_rec -d voice_out --format=float32le --channels=1 --rate=48000 --latency-msec=20 >mic.pcm &
await_condition has_samples mic.pcm
voice=$(pw-link -oI | grep -F voice_out:capture_MONO)
check_mic() {
    [[ $(pw-link -oI | grep -F voice_out:capture_MONO) == "$voice" ]] || return 1
    [[ $(pactl get-default-source) == voice_out ]] || return 1
    "$helper" nodes snapshot >snapshot.json || return 1
    python3 - "$1" "$2" <<'PY'
import array, json, sys
g = json.load(open("snapshot.json"))
nodes = {n["id"]:n["node"] for n in g["nodes"]}
assert not {"matrix_mic_processed", "matrix_mic_return"}.intersection(nodes.values())
edges = {(nodes[l["source"]],nodes[l["target"]]) for l in g["links"] if l.get("readOnly")}
assert ("easyeffects_source","voice_out") not in edges, edges
assert (("ee_sie_output_level","voice_out") in edges) == (sys.argv[1] == "effects"), edges
if sys.argv[1] == "effects":
    assert ("voice_in","ee_sie_output_level") in edges, edges
samples = array.array("f", open("mic.pcm","rb").read()[-15360:])
peak = max(map(abs, samples))
assert abs(peak - float(sys.argv[2])) < .001, (peak, sys.argv)
PY
}
expect_mic() {
    local start
    start=$(stat -c %s mic.pcm)
    await_condition test_samples "$start"
    if ! await_condition check_mic "$@"; then check_mic "$@"; return 1; fi
}
test_samples() { (( $(stat -c %s mic.pcm) > $1 + 30720 )); }
output_level=$4
start_effects() {
    "$output_level" >>effects.log 2>&1 &
    stage=$!
    await_condition has_port ee_sie_output_level:input_FL
    pw-link -P matrix_mic_processed:capture_MONO ee_sie_output_level:input_FL
}
stop_effects() {
    kill "$stage"
    wait "$stage" || true
}
connect_right() { pw-link -P matrix_mic_processed:capture_MONO ee_sie_output_level:input_FR; }
check_gap() {
    python3 - "$offset" <<'PY'
import array, itertools, sys
data = array.array("f", open("mic.pcm","rb").read()[int(sys.argv[1]):])
gap = max((sum(1 for _ in group) for silent, group in itertools.groupby(data, lambda x: abs(x) < 1.e-6) if silent), default=0)
print("Longest silent interval during switch: %.2f ms" % (gap / 48))
assert gap < 4800 and max(map(abs,data)) <= .251, gap
PY
}
expect_mic direct .25
start_effects
start_player Notification
notification=$player
pacat --playback --client-name=Fluxer --property=application.process.binary=fluxer \
    --property=node.name=fluxer-user-42 --stream-name=Jay -d bus_chat </dev/zero &
await_condition playback bus_media 1 1
start_player Playback
regular=$player
await_condition playback bus_media 2 1
expect_mic direct .25
offset=$(stat -c %s mic.pcm)
connect_right
expect_mic effects .1875
pw-link -d ee_sie_output_level:output_FR matrix_mic_return:input_AUX2
expect_mic effects .1875
stop_effects
expect_mic direct .25
check_gap
playback bus_media 2 1
pw-link -d matrix_mic_processed:capture_MONO matrix_mic_return:input_AUX0
expect_mic direct .25

pactl set-source-mute voice_out 1
expect_mic direct 0
offset=$(stat -c %s mic.pcm)
start_effects
connect_right
expect_mic effects 0
stop_effects
expect_mic direct 0
start_effects
connect_right
expect_mic effects 0
python3 - "$offset" <<'PY'
import array, sys
assert not any(array.array("f", open("mic.pcm","rb").read()[int(sys.argv[1]):]))
PY
pactl set-source-mute voice_out 0
expect_mic effects .1875
# A disconnected, muted Easy Effects Source must have no influence.
pw-cli create-node adapter '{ factory.name = support.null-audio-sink node.name = easyeffects_source
    media.class = Audio/Source/Virtual node.virtual = true audio.position = [ FL FR ] object.linger = true
    adapter.auto-port-config = { mode = dsp monitor = true position = preserve } }'
await_condition has_port easyeffects_source:input_FL
pactl set-source-mute easyeffects_source 1
expect_mic effects .1875
pw-cli destroy easyeffects_source
pactl set-source-volume voice_out 50%
expect_mic effects .0234375
pw-link -P alsa_input.fixture:capture_MONO ee_sie_output_level:input_FL
expect_mic direct .03125
pw-link -d alsa_input.fixture:capture_MONO ee_sie_output_level:input_FL
expect_mic effects .0234375
pactl set-source-volume voice_out 100%
pw-cli set-param voice_in Props '{ params = [ "mic:limit" 1.0 "mic:ceiling" -18.0 ] }' >/dev/null
expect_mic effects .125893
stop_effects
expect_mic direct .125893
playback bus_media 2 1

# Move one ungrouped card to a custom channel. Every other regular player
# follows, including a new one explicitly opened on Chat by the client.
"$helper" layout-apply '{"version":1,"a1":true,"a2":true,"buses":[
    {"id":"game","name":"Game","icon":"Game","slot":0},
    {"id":"chat","name":"Chat","icon":"Chat","slot":1},
    {"id":"media","name":"Media","icon":"Music","slot":2},
    {"id":"aux","name":"Aux","icon":"Waveform","slot":3},
    {"id":"x12345678abcd","name":"Streams","icon":"Music","slot":4}]}'
move_player bus_media bus_x12345678abcd
await_condition playback bus_x12345678abcd 2 1
start_player Playback
await_condition playback bus_x12345678abcd 3 1

# Replace every playback stream, leaving the separate caller active. One
# new player omits target.object, as Electron does on the live client.
kill "$notification" "$regular" "$player"
wait "$notification" "$regular" "$player" || true
await_condition playback bus_x12345678abcd 0 1
start_player Playback auto
start_player Playback
start_player Notification
await_condition playback bus_x12345678abcd 3 1
