#!/usr/bin/env bash
# Exercise the real panel and Plasma service without the user's input, audio or settings.
set -euo pipefail
for program in kwin_wayland dbus-run-session busctl python3; do
    command -v "$program" >/dev/null || exit 77
done
panel=$(realpath "$1")
matrix=$(realpath "$2")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
install -d -m 700 "$work"/{runtime,config,data,cache,state}
cp "$matrix" "$work/matrix.conf"
export XDG_RUNTIME_DIR="$work/runtime" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data"
export XDG_CACHE_HOME="$work/cache" XDG_STATE_HOME="$work/state" XDG_CURRENT_DESKTOP=KDE
export WAYLAND_DISPLAY=matrix-test QT_QPA_PLATFORM=wayland GSETTINGS_BACKEND=memory
export AUDIO_MATRIX_CONFIG="$work/matrix.conf" PIPEWIRE_RUNTIME_DIR="$work/runtime"
export PULSE_SERVER="unix:$work/no-pulse" DBUS_SYSTEM_BUS_ADDRESS="unix:path=$work/no-system"
unset DISPLAY XAUTHORITY APPIMAGE

dbus-run-session -- bash -s "$work" "$panel" <<'TEST'
set -euo pipefail
work=$1
panel=$2
cleanup() {
    local result=$?
    if ((result)); then cat "$work"/*.log >&2 || true; fi
    jobs -pr | xargs -r kill 2>/dev/null || true
    wait || true
}
trap cleanup EXIT
await() {
    local attempt
    for ((attempt=0; attempt<100; ++attempt)); do
        if "$@" 2>/dev/null; then return; fi
        sleep .06
    done
    echo "Timed out waiting for $*" >&2
    return 1
}
component() {
    busctl --user call org.kde.kglobalaccel /component/audio_matrix org.kde.kglobalaccel.Component "$@"
}
active() { [[ $(component isActive) == "b $1" ]]; }
has_shortcuts() {
    busctl --user --json=short call org.kde.kglobalaccel /component/audio_matrix \
        org.kde.kglobalaccel.Component allShortcutInfos | python3 -c '
import json, sys
keys = {action[0]: action[6] for action in json.load(sys.stdin)["data"][0]}
assert keys == {
    "select-channel": [0x01000045], # F22
    "lower-channel-gain": [int(sys.argv[1])],
    "raise-channel-gain": [0x01000047], # F24
}, keys
' "$1"
}
start_panel() {
    "$panel" --background >>"$work/panel.log" 2>&1 &
    controller=$!
    await active true
}
stop_panel() {
    "$panel" --quit >>"$work/panel.log" 2>&1
    wait "$controller"
    await active false
}

kwin_wayland --virtual --socket "$WAYLAND_DISPLAY" >"$work/kwin.log" 2>&1 &
await test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
await busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel allComponents >/dev/null
start_panel
await has_shortcuts "$((0x01000046))" # F23
# Mirror a change in Plasma System Settings, then ensure the next controller
# restores that assignment under the same component and action ID.
busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel setForeignShortcutKeys \
    'asa(ai)' 4 audio-matrix lower-channel-gain 'Audio Matrix' 'Selected channel · Volume −' \
    1 4 "$((0x01000044))" 0 0 0 # F21
await has_shortcuts "$((0x01000044))"
stop_panel
start_panel
await has_shortcuts "$((0x01000044))"
stop_panel
TEST
