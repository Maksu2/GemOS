# The canvas and Paint

Open Paint from the dock or from the menu of a picture in Files. On the left
are the brush, eraser, line, rectangle, ellipse and bucket, and under the
picture twelve colours and four widths. The right button picks a colour from
the picture. Undo and redo keep 12 steps each (Ctrl+Z, Ctrl+Y). New, Open,
Save and Save as are under the arrow next to the window buttons, and on
Ctrl+N, Ctrl+O, Ctrl+S and Ctrl+Shift+S.

A new picture has 600×370 pixels, the largest 1024×768. The BMP decoder takes
an uncompressed 24-bit file with a Windows header of at least 40 bytes, also
with rows from the top. Saving uses a BITMAPINFOHEADER and rows from the
bottom. PNG and JPEG: [PHOTOS.md](PHOTOS.md).

## SDK and ABI

- C uses `<gemos/canvas.h>` and `userland/canvas/draw.c`. The type
  `gemos_surface_t` describes the program's buffer and its pitch in pixels.
  `<gemos/bmp.h>` with `userland/canvas/bmp.c` encodes and decodes. Memory
  returned by the codec is given back with `free()`.
- Rust uses `gemos::canvas::{Canvas, Surface, Point, Rect, Event}`. `Surface`
  borrows the buffer and checks its size, and the standard GemOS link step
  adds the same drawing routines as in C.
- The calls are `SYS_canvas_open` (33), `SYS_canvas_present` (34) and
  `SYS_canvas_text` (35). The numbers of earlier calls and the layout of the
  16-byte event record are unchanged. A key press has type 1, a release in a
  pixel window type 10. For E0 keys the hardware code has the extra bit 0x100.
  Movement, the position where the left button was released and a resize use
  the records of graphical windows. C can wait with a timeout through
  `gemos_canvas_wait` and read `gemos_ticks_ms`. Rust returns
  `Event::Tick(ms)` when the timeout passes. With constant input, time an
  animation against a deadline of your own.
- Pixels are 0x00RRGGBB. The program passes only a rectangle and the pitch of
  the source. The kernel checks the owner of the handle, the geometry and the
  mapping of the pages before it changes the buffer it keeps for composition.
  That buffer lets it repaint an uncovered window. The compositor passes the
  damage to the same VBE blit that serves 32, 24 and 16 bits. Text uses the
  system font, with the FPU state of the process saved meanwhile.
- The size of a window's buffer is fixed once it is open. Resizing a standard
  window clips the view or shows the background outside the buffer. Paint uses
  a window of a fixed size chosen for an 800×600 screen, and moves the view
  within a larger document. Lists of 2D commands and consoles keep their
  modes. Lines and ellipses in the SDK take coordinates from −4096 to 4096 and
  widths from 1 to 32 pixels.

## Tests

```sh
make all check-cpu build/canvasprobe.elf
tools/check-i586 build/canvasprobe.elf
python3 tools/test_paint.py --bpp 32 --out build/paint-32
python3 tools/test_paint.py --bpp 16 --out build/paint-16
```

The test uses the ordinary interface in QEMU. It compares pixels on the screen
and in the file, imports a BMP from the host, opens the saved one through
Files after a restart and checks that GemFS is intact. A Rust program checks
the geometry, the rights to the buffer, partial presentation, the font, keys,
mouse movement and the timer. The measurement shows the time of a loop of
present calls in QEMU. It does not measure a physical card or the delay of the
whole way from the mouse to the screen.
