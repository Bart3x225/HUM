# HuM — Heads up music

![HuM w trybie rozwiniętym, przykładowe dane z testu UI](docs/hum.png)

W Hyprlandzie dodaj do `~/.config/hypr/bindings.lua` tylko jeśli te skróty są wolne:

```lua
o.bind("SUPER + ALT + F9", "HuM: pokaż / ukryj", os.getenv("HOME") .. "/.local/bin/hum toggle")
o.bind("SUPER + ALT + F10", "HuM: rozwiń / zwiń", os.getenv("HOME") .. "/.local/bin/hum expand")
```

W rozwiniętym widoku kliknij monitor, aby przenieść HuM na kolejny ekran, suwaki, by otworzyć ustawienia, lub strzałkę, by wrócić do trybu gry. W trybie gry kompakt nie odbiera kliknięć. Na X11 przypisz polecenia w menedżerze okien.

Test pełnoekranowego przekazywania kliknięć uruchom z katalogu projektu po zbudowaniu: `bash tests/nested.sh`. Test korzysta z osobnego kompozytora Sway bez wyświetlacza i prywatnej sesji D-Bus. Wymaga `sway`, `wtype`, `qml6`, `jq`, `gdbus` i Pythona 3.

Linux: Qt 6 Quick, layer-shell-qt na Waylandzie lub X11 z Shape, FFTW3f, libpulse (`parec`, `pactl`), `wpctl` dla głośności systemu. Budowanie: `bin/test && cmake --install build --prefix "$HOME/.local"`.

| Komenda | Funkcja |
|---|---|
| `hum toggle` | Pokaż / ukryj. Pierwsze użycie uruchamia HuM. |
| `hum expand` | Przypnij kontrolki / zwiń. Przeciągnij nagłówek, aby przenieść kartę. |
| `hum safe` | Zwiń i zablokuj hover w bieżącym procesie. |
| `hum screen` | Następny monitor, pozycja zapamiętana osobno. |
| `hum settings` | Ustawienia, Ctrl+S zapisuje, Esc zamyka bez zapisu. |
| `hum prev`, `hum play`, `hum next` | Transport MPRIS. |
| `hum quieter`, `hum louder` | Głośność odtwarzacza, jeśli dostępna. |
| `hum sys-`, `hum sys+` | Głośność całego domyślnego wyjścia PipeWire. |
| `hum quit` | Zakończ proces. |

Przypisz dwa skróty w swoim WM do `hum toggle` i `hum expand`. Wyłącz hover przed grą. Pasywny kompakt nie potrzebuje fokusu, nie próbuje odblokować kursora. W trybie pulpitu obszar karty odbiera wskaźnik. Ustawienia: `$XDG_CONFIG_HOME/hum/config.json` (domyślnie `~/.config/hum/config.json`), pozycje: `~/.local/state/hum/position.ini`. Kolory ręczne to `#RRGGBB`. Widmo pokazuje miks wyjścia. Bez MPRIS nie ma sterowania transportem. Zdalne okładki wymagają zgody na HTTPS; dzięki niej serwer okładek zobaczy Twój adres IP. Bez layer-shell lub przy ominięciu kompozytora widoczność nad grą nie jest gwarantowana.
