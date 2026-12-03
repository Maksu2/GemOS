# Installing GemOS

GemOS installs from an install CD or an install floppy. Both start the
same thing: the install floppy (`build/install.img`, `GemOS-*-install.img`
in a release) is a 1.44 MB disk with the boot area of the system disk:
stage 1 in sector 0 (without a partition table), stage 2 in sectors 1–32
and the kernel from sector 33. The install CD (`build/gemos.iso`,
`GemOS-*.iso`, made by `tools/mkiso`) carries that floppy twice: as its El
Torito boot image in floppy emulation, so the BIOS starts it as drive A
the way it starts a Windows 98 CD, and as the file `INSTALL.IMG`. Next to
it: `GEMOS.GPK` (the system package, for Version Manager), `README.TXT`
and the licences.

## Setup mode

GemOS that started from a floppy (boot drive below `0x80`: the install
floppy, or the CD in floppy emulation) runs in setup mode:

- it mounts no disk, so GemFS writes nothing anywhere (`[GemFS] Setup
  mode: no disk mounted`) and the programs run from the kernel image;
- **GemOS Setup** opens by itself, and **GemOS → Install GemOS** opens it
  again; closing it leaves a desktop that changes no disk;
- only here may a process install (`SYS_install`) or restart the machine
  (`SYS_restart`); a system started from its disk refuses both with
  `GEMOS_ERR_DENIED`.

Stage 2 asks the BIOS whether it started a CD (INT 13h AX=4B01h, the El
Torito status call) and tells the kernel (`boot_info.boot_cd`, log
`[BOOT] Started from a CD (floppy emulation)`).

## GemOS Setup

GemOS Setup (`userland/setup/main.rs`, Rust) lists the ATA disks with their
size and what is on them now: empty, GemOS, a GemFS data disk, or another
system or data. A disk needs 16 MB at least. The CD drive is not in the
list.

1. Choose a disk and **Install** (or Enter).
2. Confirm **Erase and install** (or Enter; Esc goes back). Everything on
   the disk is lost.
3. The kernel (`kernel/setup/setup.c`):
   - reads the boot area from the medium GemOS started from: `INSTALL.IMG`
     on the CD (`drivers/atapi.c`, `kernel/fs/iso9660.c`) or the floppy in
     drive A; if that has none, from the other one. It checks the kernel
     header,
   - writes stage 2 and the kernel to sectors 1… of the disk,
   - formats GemFS in partition 1 from sector 8192 to the end of the disk,
     at most 128 GiB (`gemfs_format`, GemFS v4, the same layout as
     `tools/mkgemfs format`; the only place the kernel formats). A disk
     installed by GemOS 0.3 (GemFS at most 4 GB) grows into the rest at
     the first start of a newer GemOS ([GEMFS.md](GEMFS.md), Growing),
   - writes the boot sector with stage 1 and the partition table last, so
     a disk where the install stopped does not look like a GemOS disk,
   - after an install from the CD, opens the CD drive (`[SETUP] Ejected
     the install CD`), so the next start does not come from the CD again.
4. **Restart** (or Enter): take the floppy or CD out first. The kernel
   resets the machine through the keyboard controller.

The installed disk is the same as `build/gemos.img`, only with more room
for files: at the first start GemOS puts its programs on GemFS and creates
`/Home`. Later versions and apps come through Version Manager
([PACKAGES.md](PACKAGES.md)): a USB stick with the `.gpk` files, a newer
GemOS CD in the drive, or a floppy.

## In QEMU

```bash
make run-cd      # install CD + an empty 64 MB disk (build/setup-disk.img)
make run-setup   # the same from the install floppy
```

The BIOS tries the disk first (`-boot order=cd` / `order=ca`): while it is
empty, GemOS starts from the CD or floppy; after the install, the same
command starts GemOS from the disk. Delete `build/setup-disk.img` to start
over. With a release:

```bash
qemu-img create -f raw disk.img 64M
qemu-system-i386 -m 128M -boot order=cd \
  -drive file=disk.img,if=ide,index=0,format=raw \
  -drive file=GemOS-0.3.0.iso,if=ide,index=2,media=cdrom,format=raw
```

`tools/smoke.sh --install-cd` does this headless on a PC like the Toshiba
below (Pentium-class CPU, 160 MB, 2 MB of VRAM, 800x600) and checks that
the CD drive opens, that the next start comes from the disk and that
Version Manager reads the CD; `tools/smoke.sh --install` does the same
from the floppy.

## On a real computer

GemOS is built for Pentium-class CPUs (i586: Pentium, Pentium MMX, K6,
K6-2; `make check-cpu` keeps CMOV and other i686 instructions out) and a
VESA 2.0 card with a linear framebuffer in 32, 24 or 16 bits at 800x600 or
more. Ways onto a machine such as a Toshiba Satellite 2060CDS (K6-2,
S3 ViRGE/MX with 2 MB, 800x600, a CD-ROM drive):

- **The install CD.** Burn `GemOS-*.iso` (or `build/gemos.iso`) as a disc
  image, not as a file. On Linux:

  ```bash
  wodim -v dev=/dev/sr0 speed=8 -dao GemOS-0.3.0.iso   # or cdrskin, same options
  ```

  (Brasero or K3b: "Burn image".) Use a CD-R: drives from the late 1990s
  often cannot read CD-RW. A low speed helps old drives too. Start the
  computer from the CD: many laptops of that time do it while you hold
  `C` at power-on, or after the CD drive is put first in the BIOS boot
  order. Setup opens; after the install the drive opens, take the CD out
  and restart.
- **A spare disk, no CD:** write the system disk straight to a
  CompactFlash card (an IDE adapter in place of the hard disk) or to a
  second hard disk, from another computer:

  ```bash
  diskutil list                        # macOS: find the card, /dev/diskN
  diskutil unmountDisk /dev/diskN
  sudo dd if=build/gemos.img of=/dev/rdiskN bs=1m
  ```

  GemFS is then 12 MB; installing from the CD onto the card gives it the
  whole card instead.
- **The install floppy:** a 3.5" HD (1.44 MB) disk, written the same way
  (`dd if=GemOS-0.3.0-install.img of=/dev/rdiskN bs=512` with a USB floppy
  drive).

Setup erases the disk it installs to, with any other system on it. To keep
that system (Windows 98 on the Toshiba), put another disk or a
CompactFlash card in its place first; the old disk stays untouched in a
drawer.

What to expect: while GemOS starts, its log runs on the screen in the VGA
BIOS font, and the desktop replaces it. If the kernel stops, the screen
turns red with the reason and the registers (`kernel/ui/textcon.c`); a
photo of it is enough to find the cause. A serial cable on COM1 (115200
baud, 8N1) gives the whole log. Shutdown halts with "It is now safe to turn
off the computer" where there is no ACPI to turn the machine off (GemOS
does not read the ACPI tables of a real machine yet).

## Not yet

- GemOS has not run on a real computer yet.
- USB is only for sticks with packages, read only, plugged straight into
  the computer (no hubs), on an OHCI controller.
- A kernel larger than the floppy (about 1.4 MB) does not fit in the
  install image, on the floppy or the CD.
- GemOS takes the whole disk; sharing it with another system (a boot
  manager, other partitions) is not supported.
