#!/usr/bin/env bash
# Invoke from repository root with: bash tests/nested.sh
# Use only the disposable compositor. Never send input to the user's desktop.
set -euo pipefail
if [[ ${1:-} != --private ]]; then
    exec dbus-run-session -- bash "$0" --private "$@"
fi
shift
export TMPDIR=${TMPDIR:-$PWD/build}
mkdir -p "$TMPDIR"
XDG_RUNTIME_DIR=$(mktemp -d "$TMPDIR/hm.XXXXXXXX")
export XDG_RUNTIME_DIR
export XDG_CONFIG_HOME="$XDG_RUNTIME_DIR/config" XDG_STATE_HOME="$XDG_RUNTIME_DIR/state"
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=1
export QT_NO_GLIB=1 QT_QPA_PLATFORMTHEME=basic QT_QPA_PLATFORM=wayland QT_QUICK_BACKEND=software QT_FORCE_STDERR_LOGGING=1
export PULSE_SERVER="unix:$XDG_RUNTIME_DIR/no-pulse"
unset WAYLAND_DISPLAY DISPLAY HYPRLAND_INSTANCE_SIGNATURE SWAYSOCK OMARCHY_LOOK_SCREENSHOT
export SWAYSOCK="$XDG_RUNTIME_DIR/sway.sock"
export WAYLAND_DISPLAY=wayland-1
mkdir -p build
sway -c tests/sway.conf >build/nested-sway.log 2>&1 & compositor=$!
cleanup() {
    for child in "${hud:-}" "${probe:-}" "${pointer:-}" "${kbd:-}" "$compositor"; do
        if [[ -n "$child" ]]; then kill "$child" 2>/dev/null || true; fi
    done
    wait || true
    if [[ "$XDG_RUNTIME_DIR" == "$TMPDIR"/hm.* ]]; then rm -rf -- "$XDG_RUNTIME_DIR"; fi
}
trap cleanup EXIT
sleep 1
[[ -S "$SWAYSOCK" && -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]] || { cat build/nested-sway.log; exit 1; }
python3 tests/headless_pointer.py & pointer=$!
wtype -s 18000 & kbd=$!
qml6 tests/PointerProbe.qml >build/nested-probe.log 2>&1 & probe=$!
sleep 1
click() {
    swaymsg -s "$SWAYSOCK" -q 'seat seat0 cursor set 950 84'
    swaymsg -s "$SWAYSOCK" -q 'seat seat0 cursor press button1'
    swaymsg -s "$SWAYSOCK" -q 'seat seat0 cursor release button1'
    sleep 0.25
    local count
    count=$(grep -c 'probe-click' build/nested-probe.log || true)
    if [[ "$count" != "$1" ]]; then grep -E "capabilities|pointer@|^qml:|error" build/nested-probe.log || true; echo "Expected $1 clicks, observed $count"; exit 1; fi
    grep -q "probe-click $1 true" build/nested-probe.log
    swaymsg -s "$SWAYSOCK" -t get_tree -r | jq -e '..|objects|select(.focused? == true and .name == "HUM pointer probe")' >/dev/null
    echo "probe clicks: $count, focus retained"
}
kill -0 "$probe" "$pointer" "$kbd"
click 1
if [[ ${1:-} == probe ]]; then exit 0; fi
WAYLAND_DEBUG=client build/hum expand >build/nested-hum.log 2>&1 & hud=$!
gdbus wait --session --timeout 5 eu.bartserver.HUM
sleep 0.6
# Hover is now the desktop default. Explicitly enter passive game mode.
build/hum safe
sleep 0.4
click 2
build/hum expand; sleep 0.35; click 2
build/hum safe; sleep 0.35; click 3
build/hum toggle; sleep 0.35; click 4
build/hum toggle; sleep 0.35; click 5
# A burst delivered before the next compositor frame must not accumulate deltas.
build/hum expand; sleep 0.4
kill -USR1 "$pointer"
sleep 0.65
build/hum quit; wait "$hud"; unset hud
# 1280 - 380 - 150 = 750, 48 + 30 = 78.
position=$(awk -F'[,()]' '/@Point/{print $2}' "$XDG_STATE_HOME/hum/position.ini")
echo "drag position: $position (expected 750 78)"
[[ "$position" == '750 78' ]]
