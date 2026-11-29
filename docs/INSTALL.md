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

## Not yet

- Real computers: GemOS has not been tried on one (see AGENTS.md).
- A kernel larger than the floppy (about 1.4 MB) needs a second floppy or
  compression.
- GemOS takes the whole disk; sharing it with another system (a boot
  manager, other partitions) is not supported.
