#!/bin/bash
# Installs the package like a user would, in a container of some distribution:
#
#   podman run --rm -v "$PWD:/hum:ro" -v "$PWD/build-linux:/out" fedora:latest bash /hum/tests/install.sh
#
# As root it adds what every desktop has (graphics, fonts, D-Bus) and a user with sudo, then tests as that user.
set -euo pipefail
archive=/out/HUM-linux-x86_64.tar.gz
. /etc/os-release

if [[ $(id -u) == 0 ]]; then
    {
        if command -v apt-get; then
            export DEBIAN_FRONTEND=noninteractive
            apt-get update
            apt-get install -y --no-install-recommends sudo xvfb xauth dbus libglib2.0-bin libgl1 libegl1 libopengl0 \
                libfontconfig1 libwayland-client0 libwayland-cursor0 libwayland-egl1 libx11-xcb1 libgssapi-krb5-2 \
                fonts-dejavu-core ca-certificates curl procps
        elif command -v dnf; then
            dnf install -y sudo xorg-x11-server-Xvfb dbus-daemon glib2 mesa-libGL mesa-libEGL libglvnd-opengl fontconfig \
                libwayland-client libwayland-cursor libwayland-egl libX11-xcb krb5-libs dejavu-sans-fonts procps-ng findutils gawk tar gzip
        elif command -v zypper; then
            zypper --non-interactive install sudo xorg-x11-server-Xvfb dbus-1-daemon glib2-tools Mesa-libGL1 Mesa-libEGL1 \
                libglvnd fontconfig libwayland-client0 libwayland-cursor0 libwayland-egl1 libX11-xcb1 krb5 dejavu-fonts \
                procps gawk tar gzip findutils
        elif command -v pacman; then
            pacman -Syu --noconfirm --needed sudo xorg-server-xvfb dbus glib2 libglvnd mesa fontconfig wayland libx11 ttf-dejavu
        elif command -v xbps-install; then
            xbps-install -Syu xbps
            xbps-install -Sy bash sudo xorg-server-xvfb dbus glib glib-devel libglvnd mesa fontconfig wayland libX11 mit-krb5-libs \
                dejavu-fonts-ttf procps-ng curl
        fi
    } >/tmp/setup.log 2>&1 || { tail -20 /tmp/setup.log; exit 1; }
    useradd -m tester
    echo 'tester ALL=(ALL) NOPASSWD: ALL' > /etc/sudoers.d/tester
    chmod 440 /etc/sudoers.d/tester
    exec su tester -c "HOME=/home/tester bash $0"
fi

cd
fail() { echo "FAIL $PRETTY_NAME: $1"; [[ ! -e run.log ]] || cat run.log; exit 1; }
unset WAYLAND_DISPLAY DISPLAY
# The way it arrives through curl | sh.
LANG=C sh -s -- --file "$archive" < /hum/bin/install.sh || fail "install"
hum=$HOME/.local/bin/hum
"$hum" --version
command -v parec >/dev/null || fail "parec was not installed"
grep -qF "Exec=\"$HOME/.local/lib/hum/hum\" start" .config/autostart/hum.desktop || fail "start at login"
grep -qF "Exec=\"$hum\" toggle" .local/share/applications/hum.desktop || fail "menu entry"
! ldd .local/lib/hum/hum .local/lib/hum/plugins/*/*.so 2>/dev/null | grep 'not found' | sort | uniq -c || echo "   (optional plugins only)"

cat > session.sh <<'E'
set -e
hum=$HOME/.local/bin/hum service=eu.bartserver.HUM
mode() { gdbus call --session --dest $service --object-path /HUM --method org.freedesktop.DBus.Properties.Get $service Mode; }
export QT_FORCE_STDERR_LOGGING=1 QT_QUICK_BACKEND=software
"$hum" start & pid=$!
gdbus wait --session --timeout 15 $service
[ "$(mode)" = "(<'hidden'>,)" ]
"$hum" expand; sleep 2
[ "$(mode)" = "(<'pinned'>,)" ]
# Asks GitHub over HTTPS: proves that OpenSSL and the certificates work.
"$hum" checkUpdate; sleep 6
grep -E '^state=' "$HOME/.local/state/hum/update.ini"
! grep -q '^state=failed' "$HOME/.local/state/hum/update.ini"
# The updater's way, while HUM is running.
sh "$HOME/.local/lib/hum/install.sh" --update "$1"
"$hum" settings & sleep 3; kill %2
kill -0 $pid
"$hum" quit; wait $pid
E
Xvfb :99 -screen 0 1280x800x24 >/dev/null 2>&1 & screen=$!
sleep 2
DISPLAY=:99 dbus-run-session -- bash session.sh "$archive" > run.log 2>&1 || fail "session"
kill "$screen"
! grep -E 'qrc:/|QML |is not installed|Cannot load|Could not|no version information' run.log || fail "warnings"
grep '^state=' run.log
touch .config/hum/keep
sh .local/lib/hum/install.sh --uninstall
[[ ! -e .local/lib/hum && ! -e $hum && ! -e .config/autostart/hum.desktop && -e .config/hum/keep ]] || fail "uninstall"
echo "OK $PRETTY_NAME"
