# HuM — Heads Up Music

**English** · [Polski](README.pl.md)

![HuM expanded with sample artwork, playback controls, a timeline and a volume slider](docs/hum.png)

HuM is a music overlay for Linux. The compact card shows the current track, album art and a 12-band spectrum. Expand it to pause, skip, seek or change the player's volume without leaving your current app.

**For games:** leave **Expand on hover** off. The compact card lets clicks pass through and does not request keyboard focus. Click **Safe mode** to collapse the panel and temporarily block hover. To turn it off, press `Super+Shift+M` and click the same button (now a shield), or uncheck **Safe mode** in the tray menu. This restores your saved hover preference. `hum safe` always enables safe mode, even when called twice.

## Build and install on Arch Linux or Omarchy

```bash
sudo pacman -S --needed base-devel git cmake dbus glib2 lua python noto-fonts \
  qt6-base qt6-declarative qt6-wayland qt6-svg qt6-imageformats \
  layer-shell-qt kstatusnotifieritem libxcb wayland fftw libpulse wireplumber

git clone https://github.com/Bart3x225/HuM.git
cd HuM
dbus-run-session -- bin/test
cmake --install build --prefix "$HOME/.local"
"$HOME/.local/bin/hum" toggle
```

The first command installs dependencies. `bin/test` builds HuM and runs the tests. The install step adds the executable, launcher entry and icon under `~/.local`. If `hum` is not on your `PATH`, use `~/.local/bin/hum`.

- **Display:** Wayland with the layer-shell protocol, or X11 with the Shape extension. Games that bypass the compositor may hide the overlay.
- **Audio:** HuM visualizes the default output mix using `parec` and `pactl`, not the microphone. Use PulseAudio or PipeWire with `pipewire-pulse`. System volume commands use `wpctl`.
- **Playback:** track details and controls come from MPRIS. Seeking and player volume are available only when the player supports them.

## Controls and shortcuts

| Shortcut | Command | Action |
| --- | --- | --- |
| `Super+Shift+M` | `hum expand` | Pin the controls or collapse the card. |
| `Super+Shift+Ctrl+M` | `hum toggle` | Show or hide the card. |

Both commands can start HuM. **The shortcuts require a one-time setup:**

- **Omarchy:** check `omarchy menu keybindings --print` first. The [binding snippet](share/hum-bindings.lua) assumes a `~/.local` install and overrides the existing `Super+Shift+M` binding. Copy it into `~/.config/hypr/bindings.lua` in place of any older HuM block, then run `hyprctl reload`. To remap the keys, open **Settings → Keyboard shortcuts**. Use Super, Ctrl or Alt, optionally Shift, and a letter, digit or F1–F24. Saving changes reloads Hyprland. If neither HuM shortcut uses `Super+Shift+M`, the earlier binding takes effect again.
- **Other desktops, including X11:** bind the two commands in your desktop or window manager's shortcut settings.

Drag the expanded card by its header. The monitor icon moves it to the next screen. The upper slider seeks through the track; the lower one changes only the player's volume. Click the tray icon to toggle the card, or right-click for settings and quit. Hiding the card keeps the tray icon available.

## Start at login

In **Settings**, turn on **Start at login** and click **Apply** or **Save**. HuM will open as a compact card the next time you sign in. This is off by default. On desktops with XDG Autostart support, including Omarchy, HuM manages its own `~/.config/autostart/hum.desktop` entry. Turning the switch off removes that entry without closing the running app. If your window manager does not support XDG Autostart, add `hum start` to its startup commands instead.

## Appearance and audio response

Open `hum settings`. Choose a style and use colors from the cover, your Omarchy theme or a manual `#RRGGBB` palette.

- **Spectrum sensitivity** changes bar height, not audio volume (50–300%, default 150%).
- **Pulse bands** selects which bars trigger the card's pulse and glow. Choose **Bass** (bands 1–3, the default), **All**, **None** or individual bars. Hover over a bar to see its frequency range.
- **Pulse sensitivity** changes the trigger threshold and pulse strength independently of bar height (50–300%, default 100%).

Click **Apply** to keep editing, **Ctrl+S** to save and close, or **Esc** to discard unapplied edits. **Allow HTTPS artwork** is on by default for new installations. HuM requests covers from URLs supplied by your player, so the image host can see your IP address. Turn this option off to use local artwork only. Updates preserve your choice.

Settings live in `$XDG_CONFIG_HOME/hum/config.json` (default `~/.config/hum/config.json`). `pulseBands` is a 12-bit mask from 0 to 4095, with bit 0 for the first bar. `pulseSensitivity` and `sensitivity` are separate. Per-monitor positions default to `~/.local/state/hum/position.ini`.

## Other commands

| Command | Action |
| --- | --- |
| `hum start` | Start in compact mode. Leave an existing instance unchanged. |
| `hum settings` | Open settings. |
| `hum safe` | Collapse the card and disable hover for this session. |
| `hum screen` | Move to the next monitor. |
| `hum prev`, `hum play`, `hum next` | Previous track, play/pause, next track. |
| `hum quieter`, `hum louder` | Adjust player volume. |
| `hum sys-`, `hum sys+` | Adjust the default system output volume. |
| `hum quit` | Exit HuM. |

## Test fullscreen input

After building, run `bash tests/nested.sh` from the project root. It tests click-through, focus and dragging in a headless Sway compositor with a private D-Bus session. It requires `sway`, `wtype`, `qml6`, `jq`, `gdbus` and Python 3.

## License

[MIT](LICENSE)
