# Rich Text

Rich Text stands in the dock once it is installed. Files opens `.rtf` files in
it, while `.txt` stays with the Editor. Under the bar you choose the typeface
and size, bold, italic, underline and strikethrough; a change applies to the
selected text, or to what you type next. Sizes outside the list, from 5 to
100 pt, come with `Ctrl` and `+` or `-`. `Ctrl+A` selects everything,
`Ctrl+B/I/U/T` switch styles, `Ctrl+C/X/V` use the shared clipboard (text
only), `Ctrl+O` opens, `Ctrl+S` saves and `Ctrl+Shift+S` asks for a new name.
The same commands are under the arrow next to the window buttons.

## Installing

The Rich Text package is part of a release: on its own
(`GemOS-*-rich-text.gpk`) and in `GemOS-*-usb-update.zip` together with the
system. Extract the ZIP onto a FAT USB stick and install both packages in
**Start → Versions**, GemOS first. The stick is needed only for installing: the
program, the licence and the fonts go to GemFS.

The system package holds only the kernel. The Rich Text package holds
`RICHTEXT.ELF` and eight `.GFN` files with their licence, installed in
`/Apps/rich-text/`. Your documents stay in `/Home`.

## The RTF subset and limits

- A document has up to 16,384 code points and up to 1 MiB of RTF. A path has up
  to 127 bytes, and a single GemFS name up to 55. Wrapping is computed for the
  window and keeps the paragraph marks. The canvas counts one pixel per point
  of font size.
- The file is seven-bit RTF. Unicode characters, Polish letters included, are
  saved as `\uN?` with a signed 16-bit value. Characters outside the BMP take
  two such sequences. The content keeps its code points. The eight fonts have
  glyphs for ASCII and Polish letters. Other characters show a replacement `?`.
- Reading and writing cover the header `\rtf1\ansi\ansicpg1252\deff0\uc1`, a
  table of known families, the commands `\fN`, `\fsN`, `\b`, `\i`, `\ul`,
  `\strike`, `\plain`, `\pard`, `\par`, `\tab`, and escaped braces and
  backslashes. Sizes from 5 to 100 pt are saved in half points. The reader
  takes up to 12 nested text groups. Unknown commands, fields, embedded
  objects, foreign fonts, damaged Unicode, an unclosed group or going over a
  limit make it refuse the file. The previous document then stays in the
  window. Other RTF editors may replace the new Gem families with fonts of
  their own.

## Resources and building

The eight scalable Gem fonts come from Noto and Liberation under the SIL OFL
1.1. Their names, sources, glyph range and transformation are described in
`assets/richtext/OFL-FONTS.TXT` and `tools/build_richtext_fonts.py`. The `.GFN`
files hold metrics and simplified outline edges. Rust checks the bounds and
rasterizes them in the editor's process. Italic and bold are made from the
outlines while rasterizing. The cache of masks is limited to 128 KiB. The page
is drawn in a buffer the size of the window: in the process and, as a copy, in
the kernel. The eight outline files take 289,376 bytes. The fonts are separate
files on GemFS. The system draws the toolbar with its own letters.

`make all check-cpu` builds both packages and checks the Rich Text ELF. An
ordinary build uses the ready `.GFN` files. Making them again takes Python
fontTools and the Debian source packages `fonts-noto-core` (20201225-2) and
`fonts-liberation` (1:2.1.5-3): run `python3 tools/build_richtext_fonts.py`.

```bash
rustc --edition=2024 --test userland/richtext/rtf.rs -o build/rtf-test
build/rtf-test
python3 tools/test_richtext.py --upgrade-from /path/to/0.8.1/gemos.img \
  --image build/gemos.img --bpp 32 --out build/richtext-32
python3 tools/test_richtext.py --upgrade-from /path/to/0.8.1/gemos.img \
  --image build/gemos.img --bpp 16 --out build/richtext-16
```
