# HuM — Heads up music

![HuM w trybie rozwiniętym, przykładowe dane z testu UI](docs/hum.png)

**Super+Shift+M** rozwija i zwija panel. **Super+Shift+Ctrl+M** pokazuje lub ukrywa kartę. Kliknij ikonę HuM w zasobniku, aby zmienić widoczność. Pod prawym przyciskiem znajdziesz ustawienia i zakończenie programu. Ukrycie karty nie usuwa ikony.

Na Omarchy skopiuj blok z [share/hum-bindings.lua](share/hum-bindings.lua) do `~/.config/hypr/bindings.lua` zamiast poprzednich wpisów HuM i wykonaj `hyprctl reload`. Blok zakłada instalację w `~/.local` i przejmuje Super+Shift+M od programu muzycznego. Sprawdź najpierw `omarchy menu keybindings --print`. W **Ustawienia → Skróty klawiszowe** wpisz kombinacje z Super, Ctrl lub Alt, opcjonalnie Shift oraz literą, cyfrą lub F1–F24. Zapis zmienionych skrótów przeładowuje Hyprland. Po zmianie obu skrótów na inne poprzednie przypisanie Super+Shift+M wraca. Na X11 przypisz `hum expand` i `hum toggle` w menedżerze okien.

W rozwiniętym widoku przeciągnij nagłówek, aby przesunąć kartę. Ikona monitora przenosi ją na kolejny ekran. Górny pasek pokazuje czas utworu i pozwala przewijać, dolny zmienia głośność odtwarzacza, nie całego systemu. Funkcje zależą od obsługi MPRIS przez odtwarzacz. **Czułość słupków** (50–300%, domyślnie 150%) zmienia tylko wizualizację, nie głośność muzyki.

W **Ustawienia → Pasma pulsu** wybierz dowolne z 12 pasm lub użyj przycisków **Bas** (1–3, domyślnie), **Wszystkie** albo **Żadne**. Najedź na słupek, aby sprawdzić częstotliwości. **Czułość pulsu** (50–300%, domyślnie 100%) zmienia próg wykrywania i siłę impulsu, który steruje skalą karty i poświatą. Kliknij **Zastosuj**. W JSON `pulseBands` jest maską bitową od 0 do 4095, bit 0 to pierwszy słupek. `pulseSensitivity` jest niezależne od `sensitivity`.

Test pełnoekranowego przekazywania kliknięć uruchom z katalogu projektu po zbudowaniu: `bash tests/nested.sh`. Test korzysta z osobnego kompozytora Sway bez wyświetlacza i prywatnej sesji D-Bus. Wymaga `sway`, `wtype`, `qml6`, `jq`, `gdbus` i Pythona 3.

Linux: Qt 6 Quick i Widgets, KF6 `kstatusnotifieritem`, layer-shell-qt na Waylandzie lub X11 z Shape, FFTW3f, libpulse (`parec`, `pactl`), `wpctl` dla głośności systemu. Budowanie: `bin/test && cmake --install build --prefix "$HOME/.local"`.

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

Wyłącz hover przed grą. Pasywny kompakt nie potrzebuje fokusu, nie próbuje odblokować kursora. W trybie pulpitu obszar karty odbiera wskaźnik. Ustawienia: `$XDG_CONFIG_HOME/hum/config.json` (domyślnie `~/.config/hum/config.json`), pozycje: `~/.local/state/hum/position.ini`. Kolory ręczne to `#RRGGBB`. Widmo pokazuje miks wyjścia. Bez MPRIS nie ma sterowania transportem. Zdalne okładki wymagają zgody na HTTPS; dzięki niej serwer okładek zobaczy Twój adres IP. Bez layer-shell lub przy ominięciu kompozytora widoczność nad grą nie jest gwarantowana.
