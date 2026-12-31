#!/usr/bin/env bash
set -euo pipefail
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_FORCE_STDERR_LOGGING=1
export XDG_CONFIG_HOME="$PWD/session-config" XDG_STATE_HOME="$PWD/session-state"
export PULSE_SERVER="unix:$PWD/no-pulse"
unset HYPRLAND_INSTANCE_SIGNATURE OMARCHY_LOOK_SCREENSHOT
app=$1
service=eu.bartserver.HUM
"$app" start 2>session.log & pid=$!
trap 'kill "$pid" 2>/dev/null || true; cat session.log' EXIT
gdbus wait --session --timeout 5 "$service"
mode() {
    current=$(gdbus call --session --dest "$service" --object-path /HUM --method org.freedesktop.DBus.Properties.Get "$service" Mode)
    [[ "$current" == "(<'$1'>,)" ]] || { printf 'Expected %s, got %s\n' "$1" "$current"; exit 1; }
    kill -0 "$pid"
}
mode compact
timeout 4s "$app" start; mode compact
timeout 4s "$app" expand; mode pinned
timeout 4s "$app" start; mode pinned
timeout 4s "$app" safe; mode compact
timeout 4s "$app" toggle; mode hidden
timeout 4s "$app" start; mode hidden
timeout 4s "$app" toggle; mode compact
if "$app" unknown; then exit 1; fi
mode compact
timeout 4s "$app" quit
wait "$pid"; trap - EXIT
if grep -E 'Destroyed while process|QML |qrc:/|Binding loop|Cannot assign' session.log; then exit 1; fi
test -s "$XDG_CONFIG_HOME/hum/config.json"
