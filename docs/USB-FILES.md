# Files from USB

In Files choose the USB stick on the left, open a folder, select a file or a
folder and press Ctrl+C. Choose **Home** or **System**, go to the target folder
and press Ctrl+V. The stick stays read only.

GemOS browses FAT12/16/32 with 512 B sectors on the whole stick or in the first
FAT partition of an MBR. Long VFAT names are checked against the metadata of
the short name. A name longer than 55 bytes gets an identifier after its
shortened stem and keeps an ordinary extension. Hidden files and the `._`
files of macOS are skipped. Polish letters in names: [UTF8.md](UTF8.md).

Copying reads files in portions and rolls the new copy back on an error.
Conflicting names, paths beyond the limit of GemFS, a damaged cluster chain or
a forbidden ELF file end the import of a folder with an error. Folders can be
nested 32 levels deep. Syscalls 36 and 37 belong to it. Reading a directory
returns an identifier of the medium, and operations on rows refuse identifiers
of another volume.

```sh
python3 tools/test_usb_files.py --bpp 32 --out build/usb-files-32
python3 tools/test_usb_files.py --bpp 16 --out build/usb-files-16
```
