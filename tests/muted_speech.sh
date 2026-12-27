#!/usr/bin/env bash
# Isolated PipeWire graph. The only input is the spatial preview's speech fixture.
set -euo pipefail
for program in pipewire pipewire-pulse wireplumber pw-link pw-cat pactl parec; do
    command -v "$program" >/dev/null || exit 77
done
wireplumber --version | grep -Eq '0\.[0-4]\.' && exit 77
harness=$(realpath "$1")
export LADSPA_PATH
LADSPA_PATH=$(dirname "$(realpath "$2")")
sample=$(realpath "$3")
work=$(mktemp -d)
cd "$work"
export MATRIX_SPEECH_TEST_DIR=$work HOME=$work XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data XDG_STATE_HOME=$work/state
export XDG_RUNTIME_DIR=$work PIPEWIRE_RUNTIME_DIR=$work PIPEWIRE_REMOTE=pipewire-0
export PULSE_SERVER=unix:$work/pulse/native DBUS_SESSION_BUS_ADDRESS=unix:path=$work/no-session
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$work/no-system
unset DISPLAY WAYLAND_DISPLAY PIPEWIRE_CONFIG_DIR PIPEWIRE_CONFIG_NAME WIREPLUMBER_CONFIG_DIR
cleanup() {
    local status=$?
    if ((status)); then
        cat ./*.log >&2 || true
        pw-link -iol >&2 || true
        pactl list source-outputs >&2 || true
    fi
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
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = alsa_output.fixture
      media.class = Audio/Sink audio.position = [ FL FR ] api.alsa.card = 17 } }
  # Relay samples through two DSP nodes. An explicit empty class prevents
  # PipeWire from advertising either adapter as a PulseAudio sink or source.
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = ee_sie_reverb
      application.name = EasyEffects media.class = "" media.role = DSP audio.position = [ MONO ]
      adapter.auto-port-config = { mode = dsp monitor = true position = preserve } } }
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = ee_sie_output_level
      application.name = EasyEffects media.class = "" media.role = DSP audio.position = [ MONO ]
      adapter.auto-port-config = { mode = dsp monitor = true position = preserve } } }
]
context.modules = [
  { name = libpipewire-module-filter-chain args = {
    audio.channels = 1 audio.position = [ MONO ] audio.rate = 48000
    filter.graph = { nodes = [ { type = builtin name = feed label = copy } ] }
    capture.props = { node.name = feed node.autoconnect = false node.passive = true
                      adapter.auto-port-config = { mode = dsp position = preserve } }
    playback.props = { node.name = alsa_input.fixture media.class = Audio/Source alsa.card = 42 }
  } }
  { name = libpipewire-module-filter-chain args = {
    audio.channels = 1 audio.position = [ MONO ] audio.rate = 48000
    filter.graph = {
      nodes = [ { type = ladspa name = mic plugin = voice label = audio_matrix_voice
                  control = { noise = 0 gate = 0 compress = 0 limit = 0 } } ]
      playback.volumes = [ { control = "mic:volume" } ]
    }
    capture.props = { node.name = voice_in node.passive = true node.dont-fallback = true
                      target.object = alsa_input.fixture }
    playback.props = { node.name = voice_out media.class = Audio/Source node.passive = false }
  } }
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
for ((i=0; i<24; ++i)); do cat "$sample"; done >speech.raw
pw-cat -p --raw --format s16 --rate 48000 --channels 1 --channel-map MONO --target 0 \
    -P '{ node.name = speech adapter.auto-port-config = { mode = dsp position = preserve } }' \
    speech.raw >speech.log 2>&1 &
await_condition pw-link speech:output_MONO feed:input_MONO
await_condition pactl set-source-mute voice_out 1
if [[ -n ${4:-} ]]; then
    bash "$4" "$harness"
else
    QT_FORCE_STDERR_LOGGING=1 "$harness"
fi
