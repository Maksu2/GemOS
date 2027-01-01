# Packages and Version Manager

GemOS installs apps and new versions of itself from a USB stick, a CD or
a floppy in drive A. A package is one GPK file ("GemOS PacKage"), in the
root directory of a FAT stick, an ISO 9660 CD or a FAT12 floppy, so any
computer can make one. Open **Start → Versions** (Wersje in Polish) in 1.1 and later or
**Apps → Version Manager** in earlier versions. Version Manager reads all
three when it opens and on **Check drives** or `R`, shows what is installed and what
the drives offer (the stick's packages first, then the CD's and the
floppy's, each with the icon of its drive), and installs a package with
**Install**/**Update** or Enter.

To update GemOS: copy `GemOS-*.gpk` of a newer release (or `GEMOS.GPK`
from `make all`) to a USB stick. Boot from the hard disk, plug the stick in once the desktop appears, and open Version Manager.
Choose **Update**, wait for it to finish, remove the stick, and restart. The install CD of a release holds the same package,
so a newer CD in the drive does it too. See [backup and recovery](STABILITY-RC.md#aktualizacja-i-odzyskiwanie).

## The system disk

GemOS starts from one disk (`build/gemos.img`, 16 MB):

| Sectors | Content |
|---|---|
| 0 | stage 1 with the loader record, and the MBR partition table |
| 1–32 | stage 2, its first home |
| 33–8159 | the kernel image: `GEMK`, its size and the GemOS version in the header (`kernel/entry.S`) |
| 8160–8191 | stage 2, its second home |
| 8192– | partition 1, type `0x7F`: GemFS ([GEMFS.md](GEMFS.md)) |

GemOS Setup makes such a disk from the install CD or floppy, with GemFS filling
the rest of the disk ([INSTALL.md](INSTALL.md)). The boot area holds a
kernel of up to 4,161,024 bytes. `kernel/include/boot_layout.h`, `boot/` and
the `Makefile` share these numbers. The version comes from the `VERSION`
file; the kernel logs it at boot (`[BOOT] GemOS 1.1.1`).

### The loader

Stage 2 has two homes in the boot area. The loader record, 12 bytes at offset
424 of sector 0 (`GEML`, the sector of stage 2, the sector of the one before
it), says which one is in use. Disks from before GemOS 1.1.1 have zeros there
and their stage 2 in the first home.

A system package brings only a kernel, but the kernel carries the loader it
was built with. Once the desktop is up, it compares that loader with the one
on its disk, in the background (`gemfs_update_boot_loader`). If they differ:

1. it writes the new stage 2 into the home that this start did not use, and
   reads it back;
2. it writes sector 0 with the new stage 1 and the record. That one write
   switches to the new loader, from the next start on
   (`[BOOT] New loader in sector 8160`).

Until the second step the disk starts as it did, and a start after a power
cut finishes the job. The partition table and a disk signature stay as they
are. The kernel writes nothing when the disk has this loader already, in setup
mode, or when sector 0 is not GemOS's own.

Stage 1 starts the previous stage 2 with a **Shift** key held down while the
computer starts, or by itself when it cannot read the new one. This helps
against a loader that does not work on a machine, not against a kernel that
does not.

The loader writes every step on the screen before it starts it. On a machine
that stops there, the last line names the step:

```text
GemOS Boot...
OK
GemOS Stage 2, revision 2
  A20: already on
  Memory map: OK
  Kernel: ...........................OK
  Video mode:
```

The kernel logs the same: `[BOOT] Loader revision 2 from sector 8160, A20
already on`. `tools/test_loader.py` tests all of this in QEMU.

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
  not start. That start also brings [the loader](#the-loader) of the new
  version, which the start after it uses.

Version Manager compares versions part by part as numbers (`1.10.0` is
newer than `1.9.0`); a pre-release (`0.3.0-test.2`) comes before the same
version without one. It offers **Update** for a newer version, **Install**
for a new app, and shows **Installed**, **Older**, **Restart** (GemOS
installed, not yet running) or **Not a package**.

## USB sticks

GemOS supports PCI OHCI (including the NEC controller in the Toshiba
Satellite 2060CDS) and Intel/VIA-style UHCI. GemOS scans for the first
readable full-speed mass storage device, directly or behind supported
hubs. The transport is Bulk-Only with SCSI commands and 512-byte sectors.
See [hardware 0.9.1](HARDWARE-091.md) for limits. `kernel/fs/fat.c` reads FAT12/16/32 from the whole
stick or its first FAT partition. Version Manager scans the root
directory and skips hidden files and macOS `._NAME` files. See
[USB in Files](USB-FILES.md) for importing from subdirectories.

On a Mac: Disk Utility → the stick → Erase, format **MS-DOS (FAT)**,
scheme **Master Boot Record**; then copy the `.gpk` files into it (any
name ending in `.gpk`). Windows and Linux (`mkfs.vfat`) make the same.
On the host for QEMU:

```bash
tools/mkstick stick.img build/GEMOS.GPK --mac-junk   # FAT32 in an MBR partition
tools/mkstick ls stick.img
qemu-system-i386 ... -device pci-ohci,id=ohci \
  -drive if=none,id=stick,format=raw,file=stick.img \
  -device usb-storage,bus=ohci.0,drive=stick
```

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
