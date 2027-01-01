# Photos

Copy a file or a whole folder from a USB stick in [Files](USB-FILES.md). A
double click on a PNG or JPEG opens **Photos**. The pill at the bottom has the
previous and next picture of the folder, zoom out, zoom in, fit and rotate; an
enlarged picture moves with the mouse or the arrow keys. The shortcuts are
PgUp/PgDn, 0, +/− and R. A picture smaller than the window stands at its
natural size. Edit opens it in Paint, and the menu makes it the wallpaper.

**Paint** opens PNG and JPEG, and saves PNG or BMP, depending on the choice in
the save window or the ending you type. Transparency is composed on white. PNG
files are saved as RGB8 with stored Deflate blocks, which saves processor work
at the cost of file size.

## Decoders

- PNG: the standard grey, RGB, indexed and alpha modes, the usual depths of
  1–16 bits for each mode, Adam7 and `tRNS`. It checks the CRC of chunks, the
  Adler-32 of zlib, Huffman tables, the length of the data, palette indexes and
  the bounds of the Deflate window. Unpacking takes two rows and a 32 KiB
  window besides the result buffer.
- JPEG: 8-bit baseline, grey and three components, single and interleaved
  scans, and restart markers. Large pictures use a reduced IDCT, and chroma is
  sampled by nearest neighbour. Progressive JPEG and CMYK are refused. EXIF
  metadata and ICC profiles do not change the orientation or colours.
- A file can have 20 MiB, and a picture 8192×8192 and 32 Mi pixels. It is
  reduced at most eight times, to at most 1024×768 pixels. For PNG the filter
  still goes through the whole stream, but the picture buffer gets only the
  samples of the chosen scale.

## Testing

```sh
make all check-cpu
python3 tools/test_photos.py --bpp 32 --out build/photos-32
python3 tools/test_photos.py --bpp 16 --out build/photos-16
```

The test uses FAT32 over USB/OHCI and the real windows of Files, Photos and
Paint. It compares flattened RGBA, baseline JPEG colours, a saved PNG and the
pixels after a restart. It also has a damaged PNG, a file marked as progressive
JPEG and a 12-megapixel JPEG pattern. Results from QEMU do not say how long
pictures take to open on the physical Toshiba.
