#!/bin/sh
# Installs HUM for the current user, on any x86_64 Linux with glibc 2.35 or newer:
#
#   curl -fsSL https://github.com/Bart3x225/HUM/releases/latest/download/install.sh | sh
#
# Options (after `sh -s --` when piped):
#   --uninstall        remove HUM; settings stay in ~/.config/hum
#   --no-autostart     do not start HUM at login
#   --file ARCHIVE     install a downloaded archive
#   --update ARCHIVE   replace the program only (HUM runs this itself)
set -eu

releases=https://github.com/Bart3x225/HUM/releases/latest/download
archive=HUM-linux-x86_64.tar.gz
home=${HUM_PREFIX:-$HOME/.local}
app=$home/lib/hum
link=$home/bin/hum
data=$home/share
login=${XDG_CONFIG_HOME:-$HOME/.config}/autostart/hum.desktop
work=

case ${LC_ALL:-${LC_MESSAGES:-${LANG:-}}} in pl*) polish=1 ;; *) polish= ;; esac
say() { if [ -n "$polish" ]; then printf '%s\n' "$2"; else printf '%s\n' "$1"; fi; }
die() { say "HUM: $1" "HUM: $2" >&2; exit 1; }
has() { command -v "$1" >/dev/null 2>&1; }
clean() { [ -z "$work" ] || rm -rf "$work"; }

fetch() {
    if has curl; then curl -fL --retry 2 --proto '=https' --tlsv1.2 ${3:-} -o "$2" "$1"
    elif has wget; then wget -O "$2" "$1"
    else die "curl or wget is needed." "Potrzebny jest curl albo wget."
    fi
}

check_system() {
    [ "$(uname -s)" = Linux ] || die "this installer is for Linux." "ten instalator jest dla Linuksa."
    [ "$(uname -m)" = x86_64 ] ||
        die "there is no build for $(uname -m). See the README to build it yourself." \
            "nie ma gotowej wersji dla $(uname -m). W README jest opis samodzielnego budowania."
    glibc=$(getconf GNU_LIBC_VERSION 2>/dev/null | sed 's/^glibc //') || glibc=
    if [ -z "$glibc" ] || [ -e /etc/NIXOS ]; then
        die "this system cannot run the ready build (it needs a standard glibc). See the README." \
            "ten system nie uruchomi gotowej wersji (wymaga zwykłego glibc). Zajrzyj do README."
    fi
    major=${glibc%%.*} minor=${glibc#*.} minor=${minor%%.*}
    if [ "$major" -lt 2 ] || { [ "$major" -eq 2 ] && [ "$minor" -lt 35 ]; }; then
        die "this system is too old (glibc $glibc, needs 2.35: Ubuntu 22.04, Debian 12 or newer)." \
            "ten system jest za stary (glibc $glibc, potrzeba 2.35: Ubuntu 22.04, Debian 12 lub nowsze)."
    fi
}

# HUM draws the spectrum from what `parec` records. Everything else is in the archive.
sound_tools() {
    has pactl && has parec && return
    if [ -e /run/ostree-booted ] || [ -e /etc/steamos-release ]; then set --
    elif has apt-get; then set -- apt-get install -y pulseaudio-utils
    elif has dnf; then set -- dnf install -y pulseaudio-utils
    elif has zypper; then set -- zypper --non-interactive install pulseaudio-utils
    elif has pacman; then set -- pacman -S --needed --noconfirm libpulse
    elif has xbps-install; then set -- xbps-install -y pulseaudio-utils
    elif has eopkg; then set -- eopkg install -y pulseaudio
    else set --
    fi
    if [ $# -gt 0 ] && has sudo; then
        say "The sound bars need pactl and parec. Running: sudo $*" "Słupki dźwięku potrzebują pactl i parec. Uruchamiam: sudo $*"
        sudo "$@" </dev/null || true
    fi
    has pactl && has parec ||
        say "Note: pactl or parec is missing, so the sound bars will not move. The rest works." \
            "Uwaga: brakuje pactl lub parec, więc słupki dźwięku nie będą się ruszać. Reszta działa."
}

unpack() {
    mkdir -p "$home/lib" "$home/bin"
    rm -rf "$app.new"
    mkdir "$app.new"
    tar -xzf "$1" -C "$app.new" --strip-components=1 ||
        { rm -rf "$app.new"; die "the archive is damaged." "archiwum jest uszkodzone."; }
    # Libraries of the desktop itself (graphics, fonts) are not in the archive.
    missing=$(for f in "$app.new/hum" "$app.new"/plugins/platforms/*.so; do ldd "$f" 2>/dev/null; done |
        sed -n 's/^[[:space:]]*\([^ ]*\) => not found.*/\1/p' | sort -u | tr '\n' ' ')
    if ! "$app.new/hum" --version >/dev/null 2>&1; then
        "$app.new/hum" --version >&2 || true
        rm -rf "$app.new"
        die "the program does not start here. Missing: ${missing:-unknown}" "program się tu nie uruchamia. Brakuje: ${missing:-nie wiadomo}"
    fi
    [ -z "$missing" ] || say "Note: missing system libraries: $missing" "Uwaga: brakuje bibliotek systemowych: $missing"
}

swap() {
    rm -rf "$app.old"
    [ ! -e "$app" ] || mv "$app" "$app.old"
    if ! mv "$app.new" "$app"; then
        [ ! -e "$app.old" ] || mv "$app.old" "$app"
        die "could not write to $app." "nie udało się zapisać w $app."
    fi
}

running() {
    for p in /proc/[0-9]*; do
        case $(readlink "$p/exe" 2>/dev/null) in "$app"/hum* | "$link"*) return 0 ;; esac
    done
    return 1
}

stop() {
    [ ! -x "$link" ] || ! running || "$link" quit >/dev/null 2>&1 || true
    for _ in 1 2 3 4 5 6 7 8 9 10; do running || return 0; sleep 0.3; done
}

integrate() {
    rm -f "$link"
    ln -s "$app/hum" "$link"
    mkdir -p "$data/applications" "$data/icons/hicolor/scalable/apps"
    cp "$app/share/hum.svg" "$data/icons/hicolor/scalable/apps/hum.svg"
    # Menus do not always look in ~/.local/bin.
    path=$(printf '%s' "$link" | sed 's/[\\&|]/\\&/g')
    sed "s|^Exec=hum|Exec=\"$path\"|" "$app/share/hum.desktop" > "$data/applications/hum.desktop"
    ! has update-desktop-database || update-desktop-database -q "$data/applications" 2>/dev/null || true
    ! has gtk-update-icon-cache || gtk-update-icon-cache -qtf "$data/icons/hicolor" 2>/dev/null || true
}

ours() { [ -f "$login" ] && grep -qi '^X-HUM-Managed=true' "$login"; }

uninstall() {
    stop
    ! ours || rm -f "$login"
    rm -rf "$app" "$app.old" "$app.new"
    rm -f "$link" "$data/applications/hum.desktop" "$data/icons/hicolor/scalable/apps/hum.svg"
    say "HUM was removed. Settings stay in ~/.config/hum and ~/.local/state/hum." \
        "HUM został usunięty. Ustawienia zostają w ~/.config/hum i ~/.local/state/hum."
}

main() {
    file= mode=install autostart=1
    while [ $# -gt 0 ]; do
        case $1 in
            --uninstall) mode=uninstall ;;
            --no-autostart) autostart= ;;
            --file | --update)
                [ $# -gt 1 ] || die "$1 needs a file." "$1 wymaga pliku."
                [ "$1" = --file ] || mode=update
                file=$2; shift ;;
            *) die "unknown option $1." "nieznana opcja $1." ;;
        esac
        shift
    done
    [ "$(id -u)" -ne 0 ] || die "run this as your own user, without sudo." "uruchom to na swoim koncie, bez sudo."
    if [ "$mode" = uninstall ]; then uninstall; return; fi
    check_system
    if [ "$mode" = update ]; then unpack "$file"; swap; return; fi

    if [ -z "$file" ]; then
        work=$(mktemp -d)
        trap clean EXIT
        trap 'exit 1' HUP INT TERM
        say "Downloading HUM…" "Pobieram HUM…"
        fetch "$releases/SHA256SUMS.txt" "$work/sums" -sS
        fetch "$releases/$archive" "$work/$archive" -#
        (cd "$work" && grep " [ *]*$archive\$" sums | sha256sum -c - >/dev/null 2>&1) ||
            die "the download is damaged. Try again." "pobrany plik jest uszkodzony. Spróbuj ponownie."
        file=$work/$archive
    fi
    unpack "$file"
    sound_tools
    stop
    swap
    rm -rf "$app.old"
    integrate
    if [ -n "$autostart" ]; then
        ! ours || rm -f "$login"
        "$link" --autostart || say "Note: could not turn on start at login." "Uwaga: nie udało się włączyć startu po zalogowaniu."
    fi
    if [ -n "${WAYLAND_DISPLAY:-}${DISPLAY:-}" ]; then
        (cd / && exec setsid "$link" start >/dev/null 2>&1 </dev/null) &
    fi
    say "Done. $("$link" --version) is installed. Play some music and the card appears." \
        "Gotowe. Zainstalowano $("$link" --version). Włącz muzykę, a karta się pojawi."
}

main "$@"
