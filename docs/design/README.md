# GemOS 2.0: wzorzec wyglądu

Komplet ekranów przyjęty przez autora 1 stycznia 2027. Kod w jądrze i programach ma wyglądać tak jak te makiety. Gdy coś się nie zgadza, rację ma makieta, chyba że nie mieści się w czasie na Toshibie ([próba szybkości](../../userland/probe/main.c)).

Otwórz `page/index.html` przez dowolny serwer plików, na przykład:

```bash
python3 -m http.server -d docs/design/page 8000
```

## Wybrane ustawienia

| Co | Wybór |
|---|---|
| Ikony | znaki: pełne, kolorowe kształty bez kafelków |
| Litery | Hanken Grotesk, 13 px w interfejsie; JetBrains Mono w Terminalu |
| Rogi | okno 12 px, kontrolka 7 px, dok 16 px, menu i pytania 14 px |
| Wymiary | pasek okna 40 px, wiersz listy 32 px, dok 38 px, przycisk 28 px |
| Kolor | Szmaragd (`#0f7c61` → `#064a3a`, akcent `#0b7a5e`), jasny; pięć innych i ciemny w Ustawieniach |

Wszystkie liczby są w `page/look.js` (`STONES`, `SIZE`, `ROUND`, `palette()`).

## Pliki

- `page/engine.js`: rysowanie własnym kodem na buforze pikseli, tylko tym, co GemOS policzy sam.
- `page/look.js`: kolory, wymiary i kontrolki. `page/icons.js`: znaki. `page/words.js` i `page/content.js`: napisy po polsku i angielsku.
- `page/apps.js`, `page/sheets.js`: programy, pytania, instalator, start i wyłączanie, arkusze kontrolek i znaków.
- `page/font.js`: litery wypieczone przez `bake.py` (fonty na licencji SIL OFL 1.1). Stąd biorą je też programy GemOS (`tools/bakefont`).
- `page/strona.html`: makieta nowej strony.
- `check.js` liczy kontrasty, 16 bitów i mieszczenie się napisów, `use.js` klika po makietach, `shot.js` robi zrzuty bez przeglądarki.
