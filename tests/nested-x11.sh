#!/usr/bin/env bash
# Launch a fresh Xwayland on an isolated headless compositor, never on the desktop.
set -euo pipefail
if [[ ${1:-} != --private ]]; then
    exec dbus-run-session -- bash "$0" --private
fi
export TMPDIR=${TMPDIR:-$PWD/build}
export XDG_RUNTIME_DIR
XDG_RUNTIME_DIR=$(mktemp -d "$TMPDIR/hmx.XXXXXXXX")
export XDG_CONFIG_HOME="$XDG_RUNTIME_DIR/config" XDG_STATE_HOME="$XDG_RUNTIME_DIR/state"
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=1
export QT_QPA_PLATFORMTHEME=basic QT_QPA_PLATFORM=xcb QT_QUICK_BACKEND=software QT_FORCE_STDERR_LOGGING=1
export PULSE_SERVER="unix:$XDG_RUNTIME_DIR/no-pulse"
unset WAYLAND_DISPLAY DISPLAY HYPRLAND_INSTANCE_SIGNATURE SWAYSOCK OMARCHY_LOOK_SCREENSHOT
cleanup() {
    for child in "${hud:-}" "${xwayland:-}" "${compositor:-}"; do
        if [[ -n "$child" ]]; then kill "$child" 2>/dev/null || true; fi
    done
    wait || true
    if [[ "$XDG_RUNTIME_DIR" == "$TMPDIR"/hmx.* ]]; then rm -rf -- "$XDG_RUNTIME_DIR"; fi
}
trap cleanup EXIT
sway -c tests/sway.conf >build/x11-sway.log 2>&1 & compositor=$!
export WAYLAND_DISPLAY=wayland-1
sleep 1
test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
Xwayland -noreset -nolisten tcp -displayfd 3 3>"$XDG_RUNTIME_DIR/display" >build/xwayland.log 2>&1 & xwayland=$!
sleep 1
read -r server <"$XDG_RUNTIME_DIR/display"
[[ "$server" =~ ^[0-9]+$ ]]
export DISPLAY=":$server"
build/hum expand >build/x11-hum.log 2>&1 & hud=$!
gdbus wait --session --timeout 5 eu.bartserver.HUM
sleep 0.6
build/hum safe
sleep 0.4
/usr/bin/python3 tests/x11_shape.py "$hud" compact
build/hum expand
sleep 0.4
/usr/bin/python3 tests/x11_shape.py "$hud" pinned
build/hum safe
sleep 0.4
/usr/bin/python3 tests/x11_shape.py "$hud" compact
build/hum quit
wait "$hud"; unset hud
