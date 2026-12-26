#!/usr/bin/env bash
# Measure two virtual multichannel outputs through native PipeWire taps.
set -euo pipefail
for program in pipewire pipewire-pulse wireplumber pacat pactl python3; do
    command -v "$program" >/dev/null || exit 77
done
wireplumber --version | grep -Eq '0\.[0-4]\.' && exit 77
harness=$(realpath "$1")
work=$(mktemp -d)
cd "$work"
export MATRIX_METER_TEST_DIR=$work HOME=$work XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data
export XDG_STATE_HOME=$work/state XDG_RUNTIME_DIR=$work PIPEWIRE_RUNTIME_DIR=$work PIPEWIRE_REMOTE=pipewire-0
export PULSE_SERVER=unix:$work/pulse/native DBUS_SESSION_BUS_ADDRESS=unix:path=$work/no-session
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$work/no-system
unset DISPLAY WAYLAND_DISPLAY PIPEWIRE_CONFIG_DIR PIPEWIRE_CONFIG_NAME WIREPLUMBER_CONFIG_DIR
cleanup() {
    local status=$?
    if ((status)); then cat ./*.log >&2 || true; fi
    jobs -pr | xargs -r kill 2>/dev/null || true
    wait || true
    rm -rf -- "$work"
}
trap cleanup EXIT
mkdir -p config/wireplumber/wireplumber.conf.d config/pipewire/pipewire.conf.d
cat >config/wireplumber/wireplumber.conf.d/99-test.conf <<'CONF'
wireplumber.profiles = {
  main = { hardware.audio = disabled hardware.bluetooth = disabled hardware.video-capture = disabled }
}
CONF
cat >config/pipewire/pipewire.conf.d/99-test.conf <<'CONF'
context.objects = [
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = meter_before
      media.class = Audio/Sink audio.position = [ FL FR FC LFE RL RR ] monitor.channel-volumes = false } }
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = meter_after
      media.class = Audio/Sink audio.position = [ FL FR FC LFE RL RR SL SR ] monitor.channel-volumes = true } }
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
ready() {
    pactl get-sink-volume meter_before >/dev/null && pactl get-sink-volume meter_after >/dev/null
}
await_condition ready
for sink in meter_before meter_after; do pactl set-sink-volume "$sink" 65536; done
# Only the last speaker carries a signal. Generate bounded PCM in memory.
tone() {
    python3 - "$1" <<'PY'
import math, signal, struct, sys
signal.signal(signal.SIGPIPE, signal.SIG_DFL)
n=int(sys.argv[1])
samples=[.1*math.sin(2*math.pi*i/48) if c==n-1 else 0 for i in range(48) for c in range(n)]
block=struct.pack("<%df"%len(samples), *samples)*100
for i in range(200):
    sys.stdout.buffer.write(block)
PY
}
common=(--playback --raw --rate=48000 --format=float32le)
map=front-left,front-right,front-center,lfe,rear-left,rear-right
pacat "${common[@]}" --channels=6 --channel-map="$map" -d meter_before < <(tone 6) >before.log 2>&1 &
pacat "${common[@]}" --channels=8 --channel-map="$map,side-left,side-right" -d meter_after < <(tone 8) >after.log 2>&1 &
"$harness"
