#!/usr/bin/env bash
# Runs inside the muted_speech fixture. Use its private Pulse server and a
# simulated receiver so even the unmute cases can never touch a live mic.
set -euo pipefail
[[ -n ${MATRIX_SPEECH_TEST_DIR:-} && $PWD == "$MATRIX_SPEECH_TEST_DIR" &&
    $PULSE_SERVER == "unix:$PWD/pulse/native" && $PIPEWIRE_RUNTIME_DIR == "$PWD" ]] || exit 77
export QT_QPA_PLATFORM=offscreen MATRIX_DISABLE_HDR=1 XDG_CURRENT_DESKTOP=none GSETTINGS_BACKEND=memory
unset APPIMAGE
cp "$1" ./panel
mkdir bin
printf '#!/bin/sh\nexit 1\n' >bin/systemctl
chmod +x bin/systemctl
export PATH="$PWD/bin:$PATH"
cat >audio-matrix-helper <<'PY'
#!/usr/bin/env python3
import json, sys, pathlib, time
if sys.argv[1] == 'outputs':
    print(json.dumps({'selected':['alsa_output.fixture','alsa_output.none']}))
elif sys.argv[1:5] == ['headset','42','watch','mic']:
    while True:
        state=pathlib.Path('switch').read_text().strip()
        data={} if state=='unknown' else {'muted':state=='on'}
        data['observed']=int(time.monotonic()*1000) - (5000 if state=='old' else 0)
        print(json.dumps(data), flush=True)
        pathlib.Path('observed').write_text(state)
        time.sleep(.08)
else:
    sys.exit(1)
PY
chmod +x audio-matrix-helper
echo off >switch
QT_FORCE_STDERR_LOGGING=1 ./panel --background >panel.log 2>&1 &
controller=$!
trap 'kill "$controller" 2>/dev/null || true' EXIT
wait_for() {
    for ((i=0;i<80;++i)); do
        if "$@" 2>/dev/null; then return; fi
        sleep .05
    done
    echo "Timed out waiting for $*" >&2
    exit 1
}
switch_to() {
    echo "$1" >next
    mv next switch
    wait_for grep -qx "$1" observed
    sleep .25
}
muted() { LC_ALL=C pactl get-source-mute voice_out | grep -q "Mute: $1"; }
active_meters() {
    pactl -f json list source-outputs | python3 -c '
import json, sys
props = [s["properties"] for s in json.load(sys.stdin)]
count = sum(p.get("node.name") == "matrix_meter_voice_out" and
            str(p.get("node.passive")).lower() == "false" for p in props)
sys.exit(count != int(sys.argv[1]))' "$1"
}
switch_to off
muted yes
active_meters 0
# Exercise the whole path from a muted Voice Mic through two effects to
# a recorder. The foreground Mic strip renews the activity word only
# while it can show a warning. Never write to the detector from the test.
./panel
pw-link voice_out:capture_MONO ee_sie_reverb:input_MONO
pw-link ee_sie_reverb:monitor_MONO ee_sie_output_level:input_MONO
pw-cat -r --raw --target 0 --rate 48000 --channels 1 --channel-map MONO --format s16 \
    -P '{ node.name = call }' - >call.raw &
recorder=$!
connect_call() {
    # WirePlumber can rebuild the recorder ports after the first buffers.
    if (( $(stat -c %s call.raw) >= 24000 )); then return 0; fi
    pw-link ee_sie_output_level:monitor_MONO call:input_MONO || true
    return 1
}
wait_for connect_call
python3 - <<'PY'
import pathlib, sys, time
activity = pathlib.Path("matrix-voice-activity-v1")
for _ in range(400):
    if int.from_bytes(activity.read_bytes(), sys.byteorder) >> 16:
        break
    time.sleep(.01)
else:
    raise SystemExit("Foreground Mic strip did not receive the speech warning")
PY
muted yes
kill "$recorder"
wait "$recorder" || true
python3 - <<'PY'
import pathlib, time
data = pathlib.Path("call.raw").read_bytes()
assert data and not any(data), "Muted indirect recording was not silent"
for _ in range(100):
    if pathlib.Path("matrix-voice-activity-v1").read_bytes() == bytes(4):
        break
    time.sleep(.02)
else:
    raise SystemExit("Speech detector remained armed with no consumer")
PY
./panel --action mic.mute
wait_for muted no
wait_for active_meters 1
switch_to on
wait_for muted yes
wait_for active_meters 0
./panel --action mic.mute
sleep .35
muted yes
switch_to off
wait_for muted no
wait_for active_meters 1
./panel --action mic.mute
wait_for muted yes
wait_for active_meters 0
sleep .45
muted yes
switch_to on
switch_to old
muted yes
switch_to off
muted yes
switch_to on
switch_to unknown
switch_to off
muted yes
./panel --action mic.mute
wait_for muted no
./panel --quit
wait "$controller"
trap - EXIT
grep -q 'mic-recovery event=headset hardware_mute=yes' panel.log
grep -q 'mic-recovery event=headset hardware_mute=no' panel.log
grep -q 'mic-recovery event=headset hardware_mute=unknown' panel.log
