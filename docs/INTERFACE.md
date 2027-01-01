# Interfejs GemOS 2.0

Wzorzec wyglądu to [makiety przyjęte przez autora](design/README.md). Ten dokument mówi, jak rysuje go kod i gdzie co zmienić.

## Pulpit

- **Dok** na dole: klejnot otwiera Start, obok stoją Pliki, Edytor, Terminal, Rich Text (gdy jest zainstalowany), Paint, Zdjęcia, Zadania i Ustawienia, a dalej inne uruchomione programy. Kreska pod znakiem to okno z przodu, kropka to okno w tle.
- **Start** otwiera klejnot albo Ctrl+Esc. Wystarczy pisać: szuka w programach, paczkach, ostatnich plikach i poleceniach „Uruchom ponownie” i „Wyłącz”, bez względu na polskie znaki („zdj” znajdzie Zdjęcia).
- **Zegar** w rogu otwiera Ustawienia.
- **Ustawienia** mają kolor, jasność i tapetę, datę i czas, język, dane komputera i opis systemu. Wybór leży w `/System.cfg` (`stone=`, `dark=`, `lang=`) i działa od razu we wszystkich programach.

## Jak powstaje obraz

| Co | Gdzie |
|---|---|
| Kolory | nazwy `0xFE0000nn` z `kernel/ui/theme.h`; wartości liczy `kernel/ui/palette.c` z wybranego kamienia i jasności. Program wysyła nazwę, więc zmiana koloru to jedna nowa klatka |
| Litery | `assets/ui.gfb`: Hanken Grotesk i JetBrains Mono wypieczone na hoście przez `docs/design/bake_ui.py`, osobno dla skali 1 i 2. W jądrze nie ma silnika fontów ani liczb zmiennoprzecinkowych |
| Znaki | obrysy z `docs/design/signs.js`, rasteryzowane przy pierwszym użyciu (`kernel/gfx/icons.c`) |
| Cienie i rogi | `kernel/ui/round.c` |
| Kontrolki | `kernel/ui/kit.c`: przycisk, pole, wiersz, segmenty, przełącznik, suwak, postęp i inne. Jądro samo podświetla to, nad czym jest mysz |
| Napisy | w kodzie po angielsku, oznaczone `T("…")` w C i `t!("…")` w Ruście. Polski jest w `assets/words.tsv`; `make` nie przejdzie, gdy czegoś w nim brakuje |

Program układa swoje okno sam i wysyła listę poleceń rysowania (`include/gemos/window_abi.h`). W C pomaga `userland/common/ui.h`, w Ruście `gemos::window::Frame`, a programy jądra używają `apps/system/zones.h`.

## Okna i pytania

- Okno z flagą `GEMOS_WINDOW_UNIFIED` rysuje własny pasek o wysokości 40 px; ostatnie 94 px należą do przycisków systemu (121 px, gdy okno ma menu poleceń).
- Pytania, „Otwórz” i „Zapisz jako” pokazuje jądro (`include/gemos/sheet_abi.h`, `kernel/gui/sheet.c`). Program dostaje `GEMOS_WINDOW_ANSWER`. Klawisze: Enter to pierwszy przycisk, Esc rezygnuje, N to „Nie zapisuj”.
- Jeden schowek tekstowy na cały system (`SYS_clipboard_put`, `SYS_clipboard_get`, do 128 KB).
- Program, który rysuje własne piksele, pyta o kolor przez `SYS_color` i dostaje `GEMOS_WINDOW_COLORS`, gdy kolory się zmienią.

Programy zbudowane dla 1.1 dalej działają: dostają zwykły pasek okna, a kolory i układ zostają im stare.

## Zmiany względem 1.1

- Data i godzina, tapeta i informacje o sprzęcie są w Ustawieniach.
- Paint ma stałą paletę dwunastu kolorów i pobieranie koloru z obrazu prawym przyciskiem; wpisywania kodu koloru nie ma.
- Ustawienia nie pokazują już listy urządzeń PCI; ich liczba jest w logu.
- Zadania nie pokazują stanu procesu.
