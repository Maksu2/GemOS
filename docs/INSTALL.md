# Installing GemOS from a floppy

The install floppy (`build/install.img`, `GemOS-*-install.img` in a
release) is a 1.44 MB disk with the boot area of the system disk: stage 1
in sector 0 (without a partition table), stage 2 in sectors 1–32 and the
kernel from sector 33. It starts like any boot floppy, through the BIOS.

## Setup mode

GemOS that started from a floppy (boot drive below `0x80`) runs in setup
mode:

- it mounts no disk, so GemFS writes nothing anywhere (`[GemFS] Setup
  mode: no disk mounted`) and the programs run from the kernel image;
- **GemOS Setup** opens by itself, and **GemOS → Install GemOS** opens it
  again;
- only here may a process install (`SYS_install`) or restart the machine
  (`SYS_restart`); a system started from its disk refuses both with
  `GEMOS_ERR_DENIED`.

## GemOS Setup

GemOS Setup (`userland/setup/main.rs`, Rust) lists the ATA disks with their
size and what is on them now: empty, GemOS, a GemFS data disk, or another
system or data. A disk needs 16 MB at least.

1. Choose a disk and **Install** (or Enter).
2. Confirm **Erase and install** (or Enter; Esc goes back). Everything on
   the disk is lost.
3. The kernel (`kernel/setup/setup.c`):
   - reads the boot area from the floppy in drive A and checks the kernel
     header,
   - writes stage 2 and the kernel to sectors 1… of the disk,
   - formats GemFS in partition 1 from sector 8192 to the end of the disk,
     at most 4 GB (`gemfs_format`, the same layout as `tools/mkgemfs
     format`; the only place the kernel formats),
   - writes the boot sector with stage 1 and the partition table last, so
     a disk where the install stopped does not look like a GemOS disk.
4. **Restart** (or Enter): take the floppy out first. The kernel resets
   the machine through the keyboard controller.

The installed disk is the same as `build/gemos.img`, only with more room
for files: at the first start GemOS puts its programs on GemFS and creates
`/Home`. Later versions and apps come through Version Manager
([PACKAGES.md](PACKAGES.md)).

## In QEMU

```bash
make run-setup   # install floppy + an empty 64 MB disk (build/setup-disk.img)
```

The BIOS tries the disk first (`-boot order=ca`): while it is empty, GemOS
starts from the floppy; after the install, the same command starts GemOS
from the disk. Delete `build/setup-disk.img` to start over. With a release:

```bash
qemu-img create -f raw disk.img 64M
qemu-system-i386 -m 128M -boot order=ca \
  -drive file=disk.img,if=ide,index=0,format=raw \
  -drive file=GemOS-0.3.0-install.img,if=floppy,format=raw
```

`tools/smoke.sh --install` does all of this headless and checks the disk on
the host.

## On a real computer

GemOS is built for Pentium-class CPUs (i586: Pentium, Pentium MMX, K6,
K6-2; `make check-cpu` keeps CMOV and other i686 instructions out) and a
VESA 2.0 card with a linear framebuffer in 32, 24 or 16 bits at 800x600 or
more. Two ways onto a machine such as a Toshiba Satellite 2060CDS (K6-2,
S3 ViRGE/MX with 2 MB, 800x600):

- **A spare disk, no floppy:** write the system disk straight to a
  CompactFlash card (an IDE adapter in place of the hard disk) or to a
  second hard disk, from another computer:

  ```bash
  diskutil list                        # macOS: find the card, /dev/diskN
  diskutil unmountDisk /dev/diskN
  sudo dd if=build/gemos.img of=/dev/rdiskN bs=1m
  ```

  The old disk, with its system, stays untouched in a drawer. GemFS is
  then 12 MB; installing from the floppy onto the card gives it the whole
  card instead.
- **The install floppy:** a 3.5" HD (1.44 MB) disk, written the same way
  (`dd if=GemOS-0.3.0-install.img of=/dev/rdiskN bs=512` with a USB floppy
  drive). Setup erases the disk it installs to.

What to expect: while GemOS starts, its log runs on the screen in the VGA
BIOS font, and the desktop replaces it. If the kernel stops, the screen
turns red with the reason and the registers (`kernel/ui/textcon.c`); a
photo of it is enough to find the cause. A serial cable on COM1 (115200
baud, 8N1) gives the whole log. Shutdown halts with "It is now safe to turn
off the computer" where there is no ACPI to turn the machine off.

## Not yet

- GemOS has not run on a real computer yet.
- A kernel larger than the floppy (about 1.4 MB) needs a second floppy or
  compression.
- GemOS takes the whole disk; sharing it with another system (a boot
  manager, other partitions) is not supported.
