# Polish letters

Right Alt (AltGr) with A, C, E, L, N, O, S, X and Z types ą, ć, ę, ł, ń, ó, ś,
ź and ż. Shift changes the case as usual. Save, copy, undo and the other
shortcuts still use Ctrl.

## Files and names

- The Editor keeps its text in UTF-8. A document can hold 128 KiB. The cursor,
  deleting, wrapping and selection count code points. Find ignores the case of
  ASCII and Polish letters. When a file is opened, `?` replaces each bad UTF-8
  byte, CRLF becomes LF and a tab becomes a space. The program marks the text
  as changed and saves it only when asked. A file with a NUL byte is not opened
  as text.
- A GemFS name takes up to 55 bytes of UTF-8, and a whole path up to 127.
  Names are compared byte by byte. Existing names can be read and changed. New
  names and the targets of a rename must be valid UTF-8. Damaged bytes in old
  entries are replaced when shown.
- Files reads a VFAT name of up to 255 UTF-16 units. It checks the order of the
  entries, the checksum, the padding and surrogate pairs. A bad long name gives
  way to a valid 8.3 alias. When a name is over the limit of GemFS, Files cuts
  it between characters and adds an identifier, `~xxxxxxxx`. A short extension
  is kept. A path that is too long inside a copied tree stops the copying of
  the whole tree.
- Paths with Polish letters work in Photos and Paint.

## Console and ABI

The console grid shows Polish letters from the system font. Each code point
takes one cell. Ready-made Polish letters are covered, without Unicode
normalization, grapheme clusters or cells of varying width. Glyphs outside the
font get a replacement sign. The start-up console with the BIOS font stays
ASCII.

The calls that open windows have the flags `GEMOS_CONSOLE_FLAG_UNICODE` and
`GEMOS_WINDOW_UNICODE`. Programs that pass the flag get a code point in the
event and may use the 16-bit `flags` field of a cell as a Unicode value. The
layout of messages, the call numbers, ASCII cells and the format of GemFS are
compatible with the earlier version. The `console_write` stream reads UTF-8
also from sequences split between calls.
