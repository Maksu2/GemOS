# GemOS 2.0: the reference look

The full set of screens, accepted by the author on 1 January 2027. The code of the kernel and the programs should look like these mock-ups. Where they differ, the mock-up is right.

Open `page/index.html` through any file server, for example:

```bash
python3 -m http.server -d docs/design/page 8000
```

## The choices

| What | Choice |
|---|---|
| Icons | signs: solid, colourful shapes without tiles |
| Letters | Hanken Grotesk, 13 px in the interface; JetBrains Mono in the Terminal |
| Corners | window 12 px, control 7 px, dock 16 px, menus and questions 14 px |
| Sizes | window bar 40 px, list row 32 px, dock 38 px, button 28 px |
| Colour | Emerald (`#0f7c61` → `#064a3a`, accent `#0b7a5e`), light; five more, and dark, in Settings |

All the numbers are in `page/look.js` (`STONES`, `SIZE`, `ROUND`, `palette()`).

## Files

- `page/engine.js`: drawing with its own code on a pixel buffer, only with what GemOS can compute itself.
- `page/look.js`: colours, sizes and controls. `page/icons.js`: signs. `page/words.js` and `page/content.js`: texts in Polish and English.
- `page/apps.js`, `page/sheets.js`: programs, questions, the installer, starting and shutting down, sheets of controls and signs.
- `page/font.js`: letters baked by `bake.py` (fonts under the SIL OFL 1.1). The system's letters are baked by `bake_ui.py` into `assets/ui.gfb`, and its signs by `signs.js`.
- `page/strona.html`: a mock-up of the new website.
- `check.js` computes contrasts, 16-bit colours and whether texts fit, `use.js` clicks through the mock-ups, `shot.js` takes screenshots without a browser.
