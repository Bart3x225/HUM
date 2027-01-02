# HUM — Heads Up Music

[English](README.md) · **Polski** · [Strona i demo](https://bartserver.eu/HUM/)

![HUM w trybie rozwiniętym, przykładowe dane z testu UI](docs/hum.png)

HUM to nakładka muzyczna na Linuksa i Windowsa. Zwinięta karta pokazuje tytuł utworu, okładkę i 12 pasm widma. Po rozwinięciu możesz sterować odtwarzaniem, przewijać utwór i zmieniać głośność odtwarzacza.

**Do gier:** w grach z pierwszej osoby zwykle nic nie ustawiasz: wciskasz Esc i używasz karty. W grach, w których używasz kursora, kliknij na karcie **Tryb gry**, a kliknięcia będą przez nią przechodzić. Na Hyprlandzie i Windowsie HUM pamięta to osobno dla każdej aplikacji, więc inne gry się nie zmienią (**Ustawienia → Zachowanie**). Aby go wyłączyć, rozwiń kartę skrótem i kliknij ten sam przycisk (teraz z ikoną tarczy) albo odznacz **Tryb gry** w menu zasobnika. `hum safe` włącza go wszędzie, na przykład z launchera gier.

## Linux

```bash
curl -fsSL https://github.com/Bart3x225/HUM/releases/latest/download/install.sh | sh
```

To instaluje HUM na Twoim koncie, bez kompilowania. Skrypt dodaje HUM do menu i włącza start po zalogowaniu, a karta pozostaje ukryta, dopóki czegoś nie odtworzysz. Aby usunąć HUM, uruchom `~/.local/lib/hum/install.sh --uninstall`.

- **Systemy:** 64-bitowe PC (x86_64) z glibc 2.35 lub nowszym. Sprawdzone na Ubuntu 22.04, 24.04 i 26.04, Debianie 12 i 13, Fedorze, openSUSE Tumbleweed i Archu. Systemy na nich oparte, np. Linux Mint 21 lub nowszy, też powinny działać. Alpine, NixOS i ARM wymagają budowania ze źródeł.
- **Hasło:** skrypt prosi o nie tylko wtedy, gdy brakuje `pactl` i `parec`. Zasilają one słupki dźwięku, a bez nich reszta HUM działa.
- **Opcje:** dopisz `-s -- --no-autostart` po `sh`, aby nie włączać startu po zalogowaniu.
- **Odtwarzacze:** HUM działa z każdym, który obsługuje MPRIS: Spotify, przeglądarkami, VLC i większością innych.

HUM wymaga Waylanda z protokołem layer-shell albo X11 z rozszerzeniem Shape. Do wizualizacji używa `pactl` i `parec --monitor-stream` z PulseAudio lub PipeWire z `pipewire-pulse`. HUM znajduje odtwarzacz MPRIS po identyfikatorze procesu, także po osobnym procesie dźwięku przeglądarki, albo po jednoznacznej nazwie aplikacji. Jeśli nie ma pewnego dopasowania, słupki i puls gasną. HUM nie przełącza się na miks systemu ani mikrofon. Nie da się rozdzielić kart przeglądarki, więc HUM słucha wszystkich, które odtwarzają dźwięk. Polecenia głośności systemowej korzystają z `wpctl`. W GNOME, które nie ma layer-shell, HUM sam uruchamia się przez XWayland.

### Budowanie ze źródeł

Na Arch Linux lub Omarchy:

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

`bin/test` buduje HUM i uruchamia testy. `bin/linux-package` buduje paczkę dla wszystkich dystrybucji w kontenerze Ubuntu 22.04.

## Windows 10 i 11

Pobierz instalator albo wersję przenośną ZIP z [Releases](https://github.com/Bart3x225/HUM/releases). Instalator nie wymaga uprawnień administratora. ZIP trzyma ustawienia we własnym folderze `data`. HUM nie ma podpisu cyfrowego, więc przy pierwszym uruchomieniu może pojawić się ostrzeżenie SmartScreen.

- **Odtwarzanie:** utwór, okładka i sterowanie pochodzą z systemowych kontrolek multimediów, które obsługuje Spotify i większość przeglądarek.
- **Dźwięk:** widmo słucha tylko procesu odtwarzacza (Windows 10 2004 lub nowszy), nigdy miksu systemowego ani mikrofonu.
- **Skróty:** `Ctrl+Alt+M` rozwija lub zwija kartę, `Ctrl+Alt+Shift+M` pokazuje ją lub ukrywa, a `Ctrl+Alt+L` dodaje utwór ze Spotify do polubionych. Zmienisz je w **Ustawieniach**.
- **Gry:** używaj trybu okna lub okna bez ramek. Wyłączny pełny ekran zasłania kartę. HUM niczego nie wstrzykuje do gier, ale żadna nakładka nie zagwarantuje reakcji każdego anti-cheata.
- **Kolory:** paleta Windows zastępuje Omarchy i używa koloru akcentu oraz jasnego lub ciemnego trybu.

Budowanie na Linuksie wymaga `mingw-w64-gcc`, `ninja`, `wine` i Qt:

```bash
bin/windows-sysroot
cmake -S . -B build-windows -G Ninja -DCMAKE_TOOLCHAIN_FILE=bin/windows.cmake
cmake --build build-windows
bin/windows-package build-windows ~/.cache/hum-windows/ucrt64
```

## Sterowanie i skróty

Po skonfigurowaniu skrótów **Super+Shift+M** rozwija i zwija panel. **Super+Shift+Ctrl+M** pokazuje lub ukrywa kartę. Kliknij ikonę HUM w zasobniku, aby zmienić widoczność. Pod prawym przyciskiem znajdziesz ustawienia i zakończenie programu. Ukrycie karty nie usuwa ikony.

Na Omarchy skopiuj blok z [share/hum-bindings.lua](share/hum-bindings.lua) do `~/.config/hypr/bindings.lua` zamiast poprzednich wpisów HUM i wykonaj `hyprctl reload`. Blok zakłada instalację w `~/.local` i przejmuje Super+Shift+M od programu muzycznego. Sprawdź najpierw `omarchy menu keybindings --print`. W **Ustawienia → Skróty klawiszowe** wpisz kombinacje z Super, Ctrl lub Alt, opcjonalnie Shift oraz literą, cyfrą lub F1–F24. Zapis zmienionych skrótów przeładowuje Hyprland. Po zmianie obu skrótów na inne poprzednie przypisanie Super+Shift+M wraca. Na innych pulpitach, w tym X11, przypisz `hum expand`, `hum toggle` i `hum like` w ustawieniach klawiatury. Pełne polecenia pokazują **Ustawienia → Skróty klawiszowe**.

W rozwiniętym widoku przeciągnij nagłówek, aby przesunąć kartę. Ikona monitora przenosi ją na kolejny ekran. Górny pasek pokazuje czas utworu i pozwala przewijać, dolny zmienia głośność odtwarzacza, nie całego systemu. Funkcje zależą od obsługi MPRIS przez odtwarzacz. **Czułość słupków** (50–300%, domyślnie 175%) zmienia tylko wizualizację, nie głośność muzyki.

## Playlisty i polubione utwory ze Spotify

Po połączeniu ze Spotify na rozwiniętej karcie pojawia się przycisk listy. Otwiera Twoje playlisty: wybierz jedną i kliknij piosenkę albo włącz całość okrągłym przyciskiem. Wszystko poza szukaniem działa myszką, więc klawiatura zostaje w grze. **+** przy piosence dodaje ją do kolejki.

Na górze listy są **Polubione utwory**. Serduszko obok tytułu na rozwiniętej karcie dodaje do nich bieżący utwór albo go usuwa. Działa też dla Spotify na telefonie przez KDE Connect, jeśli telefon używa tego samego konta. Przytrzymaj serduszko, aby dodać utwór do swojej playlisty.

`Super+Shift+L` (na Windowsie `Ctrl+Alt+L`) dodaje bieżący utwór do polubionych bez rozwijania karty. Dwie ikony nad playlistami otwierają **Następne**, czyli kolejkę, oraz **Szukaj**. Karta przejmuje klawiaturę tylko przy otwartym szukaniu, a Escape ją oddaje.

Spotify pozwala prywatnym twórcom obsłużyć tylko kilka osób, dlatego każdy łączy HUM przez własną, darmową aplikację Spotify. Potrzebujesz Spotify Premium.

1. Otwórz **Ustawienia → Spotify** i kliknij **Otwórz stronę Spotify**. Utwórz tam aplikację, zaznacz **Web API** i dodaj `http://127.0.0.1:8898/callback` jako Redirect URI.
2. Skopiuj **Client ID** aplikacji, wklej go w HUM i kliknij **Połącz**. Nigdzie nie wpisuj Client Secret, HUM go nie potrzebuje.
3. Zatwierdź HUM w przeglądarce. Nie zamykaj okna ustawień, dopóki nie pojawi się **Połączono**.

- Spotify musi być otwarte na jakimś urządzeniu. Jeśli nic nie gra, HUM wybiera najpierw Spotify na tym komputerze.
- Spotify nie udostępnia listy piosenek z playlist, które samo tworzy. HUM może spróbować włączyć je w całości.
- Polubione grają od klikniętego utworu, do 100 naraz.
- Połączono przed HUM 0.7? Kliknij raz **Połącz ponownie** w **Ustawienia → Spotify**, aby zezwolić na dodawanie do playlist.
- Co sześć miesięcy Spotify wymaga ponownego połączenia.
- HUM pobiera playlisty dopiero po otwarciu listy, a polubienie bieżącego utworu sprawdza tylko przy rozwiniętej karcie lub po użyciu skrótu. Tekst wpisany w szukaniu trafia do Spotify. Dane logowania są w `~/.local/state/hum/spotify.json` i może je odczytać tylko Twoje konto, a na Windowsie są też zaszyfrowane. **Rozłącz** usuwa je z HUM. Aby całkiem cofnąć dostęp, usuń też aplikację na swoim koncie Spotify.

## Tidal (beta, Windows)

Po połączeniu z Tidalem masz na karcie playlisty, polubione, szukanie i serduszko, tak jak przy Spotify. Działa to z oficjalną aplikacją Tidal na Windowsa. Tytuł, okładka, słupki i przyciski nie wymagają żadnego łączenia.

1. Otwórz **Ustawienia → Tidal · beta** i kliknij **Otwórz stronę Tidala**. Zaloguj się i utwórz aplikację. W jej ustawieniach włącz uprawnienia `collection.read`, `collection.write`, `playlists.read`, `playlists.write` i `search.read`, a jako Redirect URI dodaj dokładnie `http://localhost:8898/callback`.
2. Skopiuj **Client ID** aplikacji, wklej go w HUM i kliknij **Połącz**. HUM nie potrzebuje Client Secret.
3. Zatwierdź HUM w przeglądarce. Nie zamykaj okna ustawień, dopóki nie pojawi się **Połączono**.

- Tidal nie pozwala sterować sobą z zewnątrz, więc HUM otwiera wybrany utwór lub playlistę w aplikacji Tidal. O tym, co zagra po pojedynczym utworze, decyduje Tidal. Kolejki nie ma.
- Jeśli okno Tidala wyskoczy na wierzch, HUM spróbuje oddać miejsce grze.
- Tidal podaje Windowsowi tylko tytuł i wykonawcę, więc HUM znajduje utwór przez wyszukiwarkę Tidala. Jeśli nie ma pewności, nie pokazuje serduszka.
- HUM wczytuje listę polubionych, gdy pierwszy raz rozwiniesz kartę. Przy dużej kolekcji serduszko może pojawić się po chwili.
- Przy rozwiniętej karcie lub po użyciu skrótu do polubienia tytuł i wykonawca bieżącego utworu z Tidala trafiają do jego wyszukiwarki. Dane logowania są zaszyfrowane dla Twojego konta Windows, a **Rozłącz** je usuwa.
- Gdy połączysz oba serwisy, karta obsługuje ten, który gra.

## Karta na streamie

Włącz **Ustawienia → Transmisja**, zapisz i dodaj adres jako źródło o rozmiarze 720 × 208:

- **OBS:** źródło **Przeglądarka** z adresem `http://127.0.0.1:8899/`. Jeśli jest puste na komputerze z dwiema kartami graficznymi, wyłącz w OBS **Ustawienia → Zaawansowane → sprzętową akcelerację źródła przeglądarki** i uruchom OBS ponownie.
- **TikTok LIVE Studio:** źródło **Link** z adresem `http://hum.bartserver.eu:8899/`. Ta nazwa prowadzi tylko do Twojego komputera, bo LIVE Studio odrzuca adresy lokalne. Jeśli źródło jest puste, router może blokować takie nazwy. Dodaj wtedy wiersz `127.0.0.1 hum.bartserver.eu` do pliku `C:\Windows\System32\drivers\etc\hosts`.

Tło jest przezroczyste, a karta wygląda tak jak u Ciebie. Pojawia się, gdy gra muzyka, nawet jeśli ukryjesz HUM na swoim ekranie. Stronę otworzą tylko programy na Twoim komputerze.

## Aktualizacje

HUM raz dziennie pyta GitHuba o nowe wydanie i pobiera je w tle. Instaluje je dopiero, gdy wybierzesz **Aktualizuj** w menu zasobnika lub w **Ustawienia → Aktualizacje**, a potem uruchamia się w tym samym miejscu. Każdy plik jest porównywany z sumą SHA-256 podaną przez GitHuba.

- **Linux:** HUM najpierw sprawdza, czy nowa wersja uruchamia się w Twoim systemie. Jeśli nie, zostawia obecną wersję i otwiera stronę wydania. Działa to dla programu zainstalowanego w katalogu domowym.
- **Windows:** działa dla wersji z instalatora. Wersja przenośna tylko informuje o nowym wydaniu.
- Wyłącz **Pobieraj aktualizacje**, aby zatrzymać codzienne zapytanie. GitHub widzi Twój adres IP i wersję HUM.

## Autostart

W **Ustawieniach** włącz **Uruchamiaj po zalogowaniu** i kliknij **Zastosuj** lub **Zapisz**. HUM uruchomi się przy następnym logowaniu, a karta pojawi się, gdy włączysz muzykę. Skrypt instalacyjny na Linuksa włącza to od razu, w pozostałych przypadkach autostart jest domyślnie wyłączony. Na pulpitach z obsługą XDG Autostart, w tym Omarchy, HUM zarządza własnym wpisem `~/.config/autostart/hum.desktop`. Wyłączenie opcji usuwa ten wpis bez zamykania aplikacji. Jeśli Twój menedżer okien nie obsługuje XDG Autostart, dodaj `hum start` do jego poleceń startowych.

## Wygląd i reakcja na dźwięk

Uruchom `hum settings`. Domyślnie karta jest zaokrąglona, ma krycie 80% i kolory okładki. Możesz wybrać motyw Omarchy (tylko na Omarchy), ręczne kolory `#RRGGBB` lub gotową paletę: Dusk, Lagoon, Peach, Matcha, Paper albo Mono. Ze wszystkimi paletami działają też style Kapsuła, Halo i Duo.

![Palety Lagoon, Matcha, Peach, Paper, Mono i Dusk](docs/palettes.png)

- **Język** w nagłówku przełącza HUM między polskim, angielskim i duńskim. **Automatyczny** używa języka systemu.
- **Poświata** ma cztery style (Miękka, Neon, Tęcza, Oddech) oraz intensywność, zasięg i reakcję na rytm. **Cząsteczki** to iskry, unoszące się drobinki i fala przy mocnym uderzeniu, które można dowolnie łączyć. Efekty zatrzymują się, gdy muzyka jest wstrzymana.
- **Podążaj za aktywną aplikacją** (Hyprland i Windows, domyślnie wyłączone) przenosi kartę na używany monitor. Przeciągnij kartę, gdy dana aplikacja jest aktywna, aby wybrać dla niej miejsce. HUM wróci tam za każdym razem. Aplikacja bez własnego miejsca używa ostatniego na tym monitorze. Karta nie ucieka, gdy jest rozwinięta po najechaniu. Nazwy aplikacji i pozycje zostają w `~/.local/state/hum/position.ini`.
- **Czcionka odtwarzacza** pokazuje dostępne w systemie czcionki łacińskie. HUM preferuje JetBrains Mono lub wariant Nerd Font. Suwak **Rozmiar okna** pozostaje pod podglądem także podczas przewijania ustawień. Skaluje kartę wraz z obszarem kliknięć (75–160%). Wspólne litery tytułu i wykonawcy przesuwają się między utworami. Wyłącz animacje, by zmiana była natychmiastowa.
- **Niespodzianki:** niektóre utwory zmieniają wygląd karty i na stałe odblokowują go jako styl. Wybierz go w polu **Styl**, aby zmienić kolory, czcionkę i efekty. Twoja wersja działa też przy samej piosence. Wyłączysz to w **Ustawienia → Wygląd**.
- **Ukrywaj po przerwie** chowa pasek po pięciu minutach bez odtwarzania według MPRIS. Możesz wybrać 1–60 minut albo wyłączyć tę funkcję. Wznowienie przywraca zwiniętą kartę, ale nie odsłania paska ukrytego ręcznie.
- **Tekst piosenki na żywo** jest domyślnie wyłączony. Po włączeniu HUM wysyła tytuł, wykonawcę, album i długość widocznego utworu do [LRCLIB](https://lrclib.net/docs) przez HTTPS. Nie wymaga to logowania do Spotify ani zgody na pobieranie okładek. Na małym pasku widać bieżący wers, a po rozwinięciu także sąsiednie. Bez dopasowanego tekstu z czasami karta ma zwykły rozmiar.

W **Ustawienia → Pasma pulsu** wybierz dowolne z 12 pasm lub użyj przycisków **Bas** (1–2, domyślnie), **Wszystkie** albo **Żadne**. Najedź na słupek, aby sprawdzić częstotliwości. **Czułość pulsu** (50–300%, domyślnie 150%) zmienia próg wykrywania i siłę impulsu, który steruje skalą karty i poświatą. **Peak** (domyślnie wyłączony) sprawia, że karta podskakuje tylko przy wyraźnych uderzeniach i równo opada przez około jedną miarę, więc drżący bas nią nie trzęsie. Kliknij **Zastosuj**. W JSON `pulseBands` jest maską bitową od 0 do 4095, bit 0 to pierwszy słupek. `pulseSensitivity` jest niezależne od `sensitivity`.

## Polecenia

| Komenda | Funkcja |
|---|---|
| `hum start` | Uruchom zwiniętą kartę. Nie zmieniaj stanu już działającej aplikacji. |
| `hum toggle` | Pokaż / ukryj. Pierwsze użycie uruchamia HUM, a karta czeka na muzykę. |
| `hum expand` | Przypnij kontrolki / zwiń. Przeciągnij nagłówek, aby przenieść kartę. |
| `hum safe` | Włącz tryb gry dla wszystkich aplikacji, aż go wyłączysz. |
| `hum like` | Dodaj bieżący utwór ze Spotify do polubionych. Nigdy go nie usuwa. |
| `hum screen` | Następny monitor, pozycja zapamiętana osobno. |
| `hum settings` | Ustawienia, Ctrl+S zapisuje, Esc zamyka bez zapisu. |
| `hum prev`, `hum play`, `hum next` | Transport MPRIS. |
| `hum quieter`, `hum louder` | Głośność odtwarzacza, jeśli dostępna. |
| `hum sys-`, `hum sys+` | Głośność całego domyślnego wyjścia PipeWire. |
| `hum checkUpdate`, `hum update` | Sprawdź nową wersję, zainstaluj pobraną. |
| `hum quit` | Zakończ proces. |

## Pliki i prywatność

Ustawienia: `$XDG_CONFIG_HOME/hum/config.json` (domyślnie `~/.config/hum/config.json`), pozycje: `~/.local/state/hum/position.ini`. Opcja **Zezwól na okładki HTTPS** jest domyślnie włączona w nowych instalacjach. HUM pobiera obrazy z adresów podanych przez odtwarzacz, więc serwer okładek widzi Twój adres IP. Wyłącz tę opcję, aby korzystać tylko z lokalnych okładek. Aktualizacje zachowują Twój wybór.

## Test w trybie pełnoekranowym

Po zbudowaniu programu uruchom `bash tests/nested.sh` z katalogu projektu. Test sprawdza przekazywanie kliknięć, fokus i przeciąganie w osobnym kompozytorze Sway bez wyświetlacza i z prywatną sesją D-Bus. Wymaga `sway`, `wtype`, `qml6`, `jq`, `gdbus` i Pythona 3. Gry omijające kompozytor mogą zasłaniać nakładkę.

## Licencja

[MIT](LICENSE)
