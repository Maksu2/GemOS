# Packages and Version Manager

GemOS installs apps and new versions of itself from a CD or from a floppy
in drive A. A package is one GPK file ("GemOS PacKage"), in the root
directory of an ISO 9660 CD or a FAT12 floppy, so either can be made on
any computer. **Apps → Version Manager** reads both when it opens (and on
**Check drives** or `R`), shows what is installed and what the CD and the
floppy offer (the CD's packages first, each with the icon of its drive),
and installs a package with **Install**/**Update** or Enter. The install
CD of a release holds `GEMOS.GPK`: put a newer one in the drive to update.

## The system disk

GemOS starts from one disk (`build/gemos.img`, 16 MB):

| Sectors | Content |
|---|---|
| 0 | stage 1 (446 bytes) and the MBR partition table |
| 1–32 | stage 2 |
| 33–8191 | the kernel image: `GEMK`, its size and the GemOS version in the header (`kernel/entry.S`) |
| 8192– | partition 1, type `0x7F`: GemFS ([GEMFS.md](GEMFS.md)) |

GemOS Setup makes such a disk from the install CD or floppy, with GemFS filling
the rest of the disk ([INSTALL.md](INSTALL.md)). The boot area holds a
kernel of up to 4 MB. `kernel/include/boot_layout.h`,
`boot/stage2/loader.asm` and `tools/mkgemfs` share these numbers. The
version comes from the `VERSION` file; the kernel logs it at boot
(`[BOOT] GemOS 0.3.0`).

## GPK v1

Little endian. `kernel/pkg/gpk.h` reads it, `tools/mkgpk` writes it.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | `GPK1` |
| 4 | 4 | header size, 128 |
| 8 | 4 | size of the whole file |
| 12 | 4 | CRC-32 of everything after this field (bytes 16 to the end) |
| 16 | 1 | kind: 1 GemOS, 2 app |
| 17 | 1 | number of files, 1–16 |
| 20 | 16 | name: lower-case letters, digits, `-` (`gemos`, `hello`) |
| 36 | 32 | title, shown in Version Manager and the Apps menu |
| 68 | 24 | version: `1.2.0`, `0.3.0-test.1` |
| 92 | 16 | app: the file the Apps menu starts (a `.ELF` of the package) |

A table of 64-byte entries follows the header, one per file: name (48
bytes, a GemFS name without `/`), offset, size and CRC-32 of its data.
Every text field ends with a NUL inside it.

- **GemOS** (`gemos`): one file, `KERNEL.BIN`, a kernel image whose header
  carries the version the package names.
- **App**: up to 16 files and the program to start.

The kernel checks every CRC, the table, the names and what each kind must
contain before it writes anything.

## Installing

- An app goes to `/Apps/<name>/`: its files and `PACKAGE.INF` (the
  package header, which Version Manager and the Apps menu read). All are
  system files, so no process can change or delete them. The kernel
  writes the new version to `/Apps/<name>.new`, then deletes the old
  directory and renames the new one: until the rename, the old version is
  complete. The app is then in the Apps menu (at most 8 installed apps
  there), at boot as well.
- GemOS replaces the kernel in the boot area of the disk it runs from
  (`gemfs_write_boot_kernel`, the header sector last) and runs after the
  next start; the programs built into it reach GemFS then, as always.
  There is one copy: a write that stops half way leaves a disk that does
  not start.

Version Manager compares versions part by part as numbers (`1.10.0` is
newer than `1.9.0`); a pre-release (`0.3.0-test.2`) comes before the same
version without one. It offers **Update** for a newer version, **Install**
for a new app, and shows **Installed**, **Older**, **Restart** (GemOS
installed, not yet running) or **Not a package**.

## CDs

`drivers/atapi.c` reads the CD drive (ATAPI on an IDE channel, 2048-byte
sectors, PIO), `kernel/fs/iso9660.c` the root directory, without Joliet or
Rock Ridge: 8.3 names, which any CD burning program can write.
`tools/mkiso` makes such a CD; without `--boot` it only holds files:

```bash
tools/mkiso apps.iso HELLO.GPK --label APPS
tools/mkiso ls apps.iso
qemu-system-i386 ... -drive file=apps.iso,if=ide,index=2,media=cdrom,format=raw
```

In the QEMU monitor, `change ide1-cd0 apps.iso` puts a CD in the drive and
`eject ide1-cd0` takes it out.

## Floppies

The driver (`drivers/floppy.c`) reads drive A, a 1.44 MB disk, by ISA DMA;
`kernel/fs/fat12.c` reads the root directory. On the host:

```bash
make all                  # also build/update.img: GEMOS.GPK for this kernel
tools/mkgpk app HELLO.GPK HELLO.ELF --name hello --title Hello \
  --version 1.0.0 --program HELLO.ELF
tools/mkfloppy apps.img HELLO.GPK --label APPS
tools/mkgpk info HELLO.GPK
make run FLOPPY=apps.img  # or in the QEMU monitor: change floppy0 apps.img
```

Release launchers put the update floppy of their version in drive A at
every start and keep the system disk with your files: a newer launcher
updates GemOS through Version Manager.
