# Installing GemOS

The install CD (`build/gemos.iso`, built by `make install-cd`) starts via
El Torito no-emulation boot. The BIOS loads the first CD block, then the
CD loader reads the rest through extended INT 13h calls. Setup uses
`INSTALL.IMG`, which holds the boot area to write to the HDD. This keeps
the HDD layout: stage 1 in sector 0, stage 2 in sectors 1–32 and the
kernel from sector 33. The ISO also carries `GEMOS.GPK`, `README.TXT` and
the licences. A separate legacy floppy (`build/install.img`) remains
available for a kernel that fits on 1.44 MB media.

## Setup mode

GemOS runs in setup mode when started from the no-emulation install CD
or a floppy, including an older CD in floppy emulation:

- it mounts no disk, so GemFS writes nothing anywhere (`[GemFS] Setup
  mode: no disk mounted`) and the programs run from the kernel image;
- **GemOS Setup** opens by itself. In 1.1, search for **Install GemOS** in
  **Start** to reopen it. Earlier versions use **GemOS → Install GemOS**.
  Closing Setup leaves a desktop that changes no disk;
- only here may a process install (`SYS_install`) or restart the machine
  (`SYS_restart`); a system started from its disk refuses both with
  `GEMOS_ERR_DENIED`.

The CD loader sets `boot_info.boot_cd` and the kernel logs
`[BOOT] Started from a CD (no emulation)`. The legacy floppy loader still
checks for El Torito floppy emulation with INT 13h AX=4B01h.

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
command starts GemOS from the disk. Use a fresh empty image for each installation test. With a release:

```bash
qemu-img create -f raw disk.img 64M
qemu-system-i386 -m 128M -boot order=cd \
  -drive file=disk.img,if=ide,index=0,format=raw \
  -drive file=GemOS-1.0.0-rc1.iso,if=ide,index=2,media=cdrom,format=raw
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
  wodim -v dev=/dev/sr0 speed=8 -dao GemOS-1.0.0-rc1.iso   # or cdrskin, same options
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
baud, 8N1) gives the whole log. If firmware shutdown is unavailable, GemOS halts and shows "It is now safe to turn off the computer."

If it stops before that, in text mode, the last line names the step that did
not end ([the loader](PACKAGES.md#the-loader)). After an update, a start with
**Shift** held down uses the loader from before it. A USB stick in the port at
power-on stopped GemOS up to 1.1.0 on the Toshiba; see
[hardware](HARDWARE-091.md#starting-with-a-usb-stick-plugged-in).

See the [candidate checklist](STABILITY-RC.md#the-trial-on-the-toshiba) for what to
compare on the laptop.

## Not yet

- A BIOS with floppy emulation only needs an older CD or the legacy
  install floppy. See [hardware 0.9.1](HARDWARE-091.md) for BIOS and USB limits.
- GemOS takes the whole disk; sharing it with another system (a boot
  manager, other partitions) is not supported.
