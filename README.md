# HUM — Heads Up Music

**English** · [Polski](README.pl.md) · [Website and live demo](https://bartserver.eu/HUM/en/)

![HUM expanded with sample artwork, playback controls, a timeline and a volume slider](docs/hum.png)

HUM is a music overlay for Linux and Windows. The compact card shows the current track, album art and a 12-band spectrum. Expand it to pause, skip, seek or change the player's volume without leaving your current app.

**For games:** first-person games usually need no setup: press Esc and use the card. In games that use the cursor, click **Safe mode** on the card; clicks then go through it. On Hyprland and Windows HUM remembers this for each app, so other games are not affected (**Settings → Behavior**). To turn it off, expand the card with the shortcut and click the same button (now a shield), or uncheck **Safe mode** in the tray menu. `hum safe` turns it on everywhere, for example from a game launcher.

## Linux

```bash
curl -fsSL https://github.com/Bart3x225/HUM/releases/latest/download/install.sh | sh
```

This installs HUM for your user, with no compiling. It adds HUM to the app menu and starts it at login; the card stays hidden until you play something. To remove it, run `~/.local/lib/hum/install.sh --uninstall`.

- **Systems:** 64-bit PCs (x86_64) with glibc 2.35 or newer. Tested on Ubuntu 22.04, 24.04 and 26.04, Debian 12 and 13, Fedora, openSUSE Tumbleweed and Arch. Systems based on them, such as Linux Mint 21 or newer, should work too. Alpine, NixOS and ARM need a build from source.
- **Password:** the script asks for it only if `pactl` and `parec` are missing. They feed the sound bars, and HUM works without them.
- **Options:** add `-s -- --no-autostart` after `sh` to skip starting at login.
- **Display:** Wayland with the layer-shell protocol, or X11 with the Shape extension. On GNOME, which has no layer shell, HUM runs through XWayland by itself. Games that bypass the compositor may hide the overlay.
- **Audio:** HUM uses `pactl` and `parec --monitor-stream` to visualize only the active MPRIS player. It finds the player by process ID, including a browser's own audio process, or by a unique application name. If nothing matches clearly, the spectrum and pulse stop. It never falls back to the system mix or microphone. Browser tabs cannot be separated, so HUM listens to all tabs that play sound. Use PulseAudio or PipeWire with `pipewire-pulse`. System volume commands use `wpctl`.
- **Playback:** track details and controls come from MPRIS, so HUM works with every player that supports it: Spotify, browsers, VLC and most others. Seeking and player volume are available only when the player supports them.

### Build from source

On Arch Linux or Omarchy:

```bash
sudo pacman -S --needed base-devel git cmake dbus glib2 lua python noto-fonts \
  qt6-base qt6-declarative qt6-wayland qt6-svg qt6-imageformats \
  layer-shell-qt kstatusnotifieritem libxcb wayland libpulse wireplumber

git clone https://github.com/Bart3x225/HUM.git
cd HUM
dbus-run-session -- bin/test
cmake --install build --prefix "$HOME/.local"
"$HOME/.local/bin/hum" toggle
```

`bin/test` builds HUM and runs the tests. `bin/linux-package` builds the download for all distributions in an Ubuntu 22.04 container.

## Windows 10 and 11

Download the installer or the portable ZIP from [Releases](https://github.com/Bart3x225/HUM/releases). The installer needs no administrator rights. The ZIP keeps its settings in its own `data` folder. HUM is not code-signed, so SmartScreen may warn you on first launch.

- **Playback:** track details, covers and controls come from Windows' own media controls, which Spotify and most browsers support.
- **Audio:** the spectrum listens only to the player's process (Windows 10 2004 or later), never to the system mix or microphone.
- **Shortcuts:** `Ctrl+Alt+M` expands or collapses the card, `Ctrl+Alt+Shift+M` shows or hides it, `Ctrl+Alt+L` likes the current Spotify song. Change them in **Settings**.
- **Games:** use borderless or windowed mode. Exclusive fullscreen hides the card. HUM does not inject anything into games, but no overlay can promise how every anti-cheat reacts.
- **Colors:** the Windows palette replaces Omarchy and follows your accent color and light or dark mode.

To build it on Linux with `mingw-w64-gcc`, `ninja`, `wine` and Qt installed:

```bash
bin/windows-sysroot
cmake -S . -B build-windows -G Ninja -DCMAKE_TOOLCHAIN_FILE=bin/windows.cmake
cmake --build build-windows
bin/windows-package build-windows ~/.cache/hum-windows/ucrt64
```

## Controls and shortcuts

| Shortcut | Command | Action |
| --- | --- | --- |
| `Super+Shift+M` | `hum expand` | Pin the controls or collapse the card. |
| `Super+Shift+Ctrl+M` | `hum toggle` | Show or hide the card. |

Both commands can start HUM. `hum toggle` and `hum start` then wait for music before showing the card. **The shortcuts require a one-time setup:**

- **Omarchy:** check `omarchy menu keybindings --print` first. The [binding snippet](share/hum-bindings.lua) assumes a `~/.local` install and overrides the existing `Super+Shift+M` binding. Copy it into `~/.config/hypr/bindings.lua` in place of any older HUM block, then run `hyprctl reload`. To remap the keys, open **Settings → Keyboard shortcuts**. Use Super, Ctrl or Alt, optionally Shift, and a letter, digit or F1–F24. Saving changes reloads Hyprland. If neither HUM shortcut uses `Super+Shift+M`, the earlier binding takes effect again.
- **Other desktops, including X11:** bind the two commands in your desktop or window manager's shortcut settings. **Settings → Keyboard shortcuts** shows them with the full path.

Drag the expanded card by its header. The monitor icon moves it to the next screen. The upper slider seeks through the track; the lower one changes only the player's volume. Click the tray icon to toggle the card, or right-click for settings and quit. Hiding the card keeps the tray icon available.

## Spotify playlists and liked songs

With Spotify connected, the expanded card gets a list button. It opens your playlists: pick one, then click a song, or use the round button to play the whole list. Everything except search works with the mouse, so your game keeps the keyboard. The **+** beside a song adds it to the queue.

**Liked Songs** is at the top of the list. The heart beside the title of the expanded card adds the current song to them or removes it. It also works for Spotify on your phone through KDE Connect, if the phone uses the same account. Hold the heart to add the song to one of your playlists.

`Super+Shift+L` (`Ctrl+Alt+L` on Windows) likes the current song without opening the card. Two icons above the playlists open **Up next**, which shows the queue, and **Search**. The card takes the keyboard only while the search is open; Escape gives it back.

Spotify only lets individual developers serve a handful of people, so each HUM user connects through their own free Spotify app. You need Spotify Premium.

1. Open **Settings → Spotify** and click **Open Spotify's page**. Create an app there, select **Web API** and add `http://127.0.0.1:8898/callback` as its Redirect URI.
2. Copy the app's **Client ID**, paste it into HUM and click **Connect**. Do not enter the Client Secret anywhere; HUM does not need it.
3. Approve HUM in your browser. Keep the settings window open until it says **Connected**.

- Spotify must be open on some device. If nothing is playing, HUM prefers the Spotify on this computer.
- Spotify does not share the songs of playlists it made itself. HUM can still try to play them as a whole.
- Liked songs play from the one you click, up to 100 at a time.
- Connected before HUM 0.7? Click **Connect again** in **Settings → Spotify** once to allow adding songs to playlists.
- Spotify asks you to connect again every six months.
- HUM asks Spotify for your playlists only when you open the list, and whether you like the current song only while the card is expanded or when you use the shortcut. What you type into the search goes to Spotify. The sign-in is kept in `~/.local/state/hum/spotify.json`, readable only by you; on Windows it is also encrypted for your account. **Disconnect** deletes it from HUM. To withdraw access completely, remove the app in your Spotify account as well.

## Tidal (beta, Windows)

With Tidal connected, the card has your playlists, your liked songs, search and the heart, as with Spotify. It works with the official Tidal app for Windows. Title, cover, bars and buttons need no connection at all.

1. Open **Settings → Tidal · beta** and click **Open Tidal's page**. Sign in and create an app. In its settings turn on the scopes `collection.read`, `collection.write`, `playlists.read`, `playlists.write` and `search.read`, and add `http://localhost:8898/callback` as the Redirect URI, exactly like this.
2. Copy the app's **Client ID**, paste it into HUM and click **Connect**. HUM does not need the Client Secret.
3. Approve HUM in your browser. Keep the settings window open until it says **Connected**.

- Tidal offers no remote control, so HUM opens the chosen song or playlist in the Tidal app. What plays after a single song is up to Tidal. There is no queue.
- If the Tidal window comes to the front, HUM tries to give your game its place back.
- Tidal tells Windows only the title and the artist, so HUM finds the song through Tidal's search. If it is not sure, it shows no heart.
- HUM reads the list of your liked songs when you first expand the card. With a large collection the heart may appear after a while.
- While the card is expanded, or when you use the like shortcut, the title and artist of the current Tidal song go to Tidal's search. The sign-in is encrypted for your Windows account, and **Disconnect** deletes it.
- With both services connected, the card serves the one that plays.

## Show the card on a stream

Turn on **Settings → Streaming**, save, and add the address as a source of 720 × 208:

- **OBS:** a **Browser** source with `http://127.0.0.1:8899/`. If it stays empty on a computer with two graphics cards, turn off **Settings → Advanced → Browser Source Hardware Acceleration** in OBS and restart it.
- **TikTok LIVE Studio:** a **Link** source with `http://hum.bartserver.eu:8899/`. That name only points to your own computer, because LIVE Studio refuses local addresses. If the source stays empty, your router may block such names; add the line `127.0.0.1 hum.bartserver.eu` to `C:\Windows\System32\drivers\etc\hosts`.

The background is transparent and the card follows your look. It appears while music plays, even if you hide HUM on your own screen. Only programs on your computer can open the page.

## Updates

HUM asks GitHub for a new release once a day and downloads it in the background. It installs only when you choose **Update** in the tray menu or in **Settings → Updates**, then starts again in the same place. Every download is checked against the SHA-256 published by GitHub.

- **Linux:** HUM first checks that the new version starts on your system and otherwise keeps your version and opens the release page. This works for a copy installed in your home folder.
- **Windows:** works for the installer. The portable version only tells you about a new release.
- Turn off **Download updates** to stop the daily request. GitHub sees your IP address and HUM's version.

## Start at login

In **Settings**, turn on **Start at login** and click **Apply** or **Save**. HUM starts the next time you sign in, and the card appears when you play something. The Linux install script turns this on; otherwise it is off by default. On desktops with XDG Autostart support, including Omarchy, HUM manages its own `~/.config/autostart/hum.desktop` entry. Turning the switch off removes that entry without closing the running app. If your window manager does not support XDG Autostart, add `hum start` to its startup commands instead.

## Appearance and audio response

Open `hum settings` to preview changes. The default card is Rounded at 80% opacity and uses the cover colors. Pick Omarchy (on Omarchy only), custom `#RRGGBB` colors or Dusk, Lagoon, Peach, Matcha, Paper or Mono. Try Capsule, Halo or Duo with any palette.

![Lagoon, Matcha, Peach, Paper, Mono and Dusk](docs/palettes.png)

- **Language** in the header switches HUM between English, Polish and Danish. **Automatic** follows your system's language.
- **Glow** has four styles (Soft, Neon, Rainbow, Breathing) with intensity, reach and beat response. **Particles** adds sparks, floating dust and a wave on strong hits; combine them freely. Effects stop while music is paused.
- **Follow the active app** (Hyprland and Windows, off by default) moves the card to the monitor you are using. Drag the card while an app is focused to choose its spot there; HUM returns to it whenever you come back. An app without a spot uses the last one on that monitor. The card never moves while the pointer is over it in hover mode. App names and positions stay in `~/.local/state/hum/position.ini`.
- **Player font** lists installed Latin fonts, preferring JetBrains Mono or its Nerd Font variant when available. The **Window size** slider stays right below the preview as you scroll. It scales the card and its pointer area together (75–160%). Shared letters move between track titles and artist names; disable **Motion** for instant changes.
- **Surprises:** some songs change how the card looks and unlock that look as a style for good. Choose it under **Style** to change its colors, font and effects; your version is used for the song as well. Turn this off in **Settings → Look**.
- **Hide when idle** hides the card after five minutes without MPRIS playback. Set the delay to 1–60 minutes or disable it. Resuming playback restores the compact card, unless you hid it manually.
- **Synced lyrics** is off by default. When enabled, HUM sends the visible track's title, artist, album and duration to [LRCLIB](https://lrclib.net/docs) over HTTPS. This is separate from artwork permission and does not use your Spotify account. The compact card shows the current line; expand it for the surrounding lines. If no timed match is available, the card keeps its normal layout.

- **Spectrum sensitivity** changes bar height, not audio volume (50–300%, default 175%).
- **Pulse bands** selects which bars trigger the card's pulse and glow. Choose **Bass** (bands 1–2, the default), **All**, **None** or individual bars. Hover over a bar to see its frequency range.
- **Pulse sensitivity** changes the trigger threshold and pulse strength independently of bar height (50–300%, default 150%).
- **Peak** makes the card jump only on hits that stand out, then settle evenly in about one beat. Trembling bass no longer shakes it. Off by default.

Click **Apply** to keep editing, **Ctrl+S** to save and close, or **Esc** to discard unapplied edits. **Allow HTTPS artwork** is on by default for new installations. HUM requests covers from URLs supplied by your player, so the image host can see your IP address. Turn this option off to use local artwork only. Updates preserve your choice.

Settings live in `$XDG_CONFIG_HOME/hum/config.json` (default `~/.config/hum/config.json`). `pulseBands` is a 12-bit mask from 0 to 4095, with bit 0 for the first bar. `pulseSensitivity` and `sensitivity` are separate. Per-monitor positions default to `~/.local/state/hum/position.ini`.

## Other commands

| Command | Action |
| --- | --- |
| `hum start` | Start and wait for music. Leave an existing instance unchanged. |
| `hum settings` | Open settings. |
| `hum safe` | Turn safe mode on for every app, until you turn it off. |
| `hum like` | Add the current Spotify song to Liked Songs. Never removes it. |
| `hum screen` | Move to the next monitor. |
| `hum prev`, `hum play`, `hum next` | Previous track, play/pause, next track. |
| `hum quieter`, `hum louder` | Adjust player volume. |
| `hum sys-`, `hum sys+` | Adjust the default system output volume. |
| `hum checkUpdate`, `hum update` | Look for a new version, install the downloaded one. |
| `hum quit` | Exit HUM. |

## Test fullscreen input

After building, run `bash tests/nested.sh` from the project root. It tests click-through, focus and dragging in a headless Sway compositor with a private D-Bus session. It requires `sway`, `wtype`, `qml6`, `jq`, `gdbus` and Python 3.

## License

[MIT](LICENSE)
