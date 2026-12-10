<div align="center">
  <h1>GemOS</h1>
  <p><strong>A 32-bit x86 desktop operating system with a C and assembly kernel and Rust apps</strong></p>
  <p>
    <a href="https://github.com/Maksu2/GemOS/releases"><img alt="Download GemOS" src="https://img.shields.io/badge/Download-GemOS-B45436?style=for-the-badge&logo=github"></a>
    <a href="https://github.com/Maksu2/GemOS/actions/workflows/ci.yml"><img alt="CI runs" src="https://img.shields.io/badge/CI-QEMU-202123?style=for-the-badge&logo=githubactions"></a>
    <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/License-MIT-595751?style=for-the-badge"></a>
  </p>
  <img src="docs/assets/screenshots/release-desktop.png" alt="GemOS graphite desktop with Files, the Text Editor and the Terminal in windows of different sizes" width="900">
  <p><a href="#download-and-run">Download and run</a> · <a href="#current-userland">Apps</a> · <a href="#build-run-and-debug">Build from source</a> · <a href="https://github.com/Maksu2/GemOS/wiki">Wiki</a></p>
</div>

GemOS has its own bootloader, kernel, GemFS storage and desktop shell. Files (the file manager), Version Manager, Terminal, About and the text editor run in isolated user processes. The graphite desktop uses flat windows and a rust accent to mark focus and selection.

## Download and run

Pick your platform and extract its ZIP. Each package contains one launcher with the system disk and the update floppy embedded. [GitHub Releases](https://github.com/Maksu2/GemOS/releases)

| Host | Download | Start |
| --- | --- | --- |
| Apple Silicon Mac | `GemOS-Apple-Silicon-*.zip` | Double-click `RunGemOS.command` |
| Windows x64 | `GemOS-Windows-x64-*.zip` | Double-click `RunGemOS.bat` |
| Linux | `GemOS-Linux-*.zip` | Run `./RunGemOS.sh` |

The Mac launcher installs QEMU through Homebrew when needed. The Windows launcher uses an existing QEMU or installs the tested QEMU 11.1.0 Windows build (2026-08-11) through WinGet. The 2026-12-05 Windows build hung on our runner before the guest started. If yours hangs, use the [tested Windows installer](https://qemu.weilnetz.de/w64/2026/qemu-w64-setup-20260811.exe) or set `QEMU` to the path of a working `qemu-system-i386.exe` before launching. Linux uses the distribution's QEMU with desktop display support. On Debian or Ubuntu install `qemu-system-x86` and `qemu-system-gui`.

Open **Apps → Files** to start in `~`, your documents folder. Right-click empty space for **New Folder**, **New Text File** or **Paste**, or a file or folder for **Open**, **Rename**, **Copy** or **Delete** (the Delete key, Ctrl+C and Ctrl+V work too). Double-click a `.txt` file to open it in the Text Editor. Drag any window edge or corner to resize it; the maximize button fills the desktop and a second click gives the old size back. Click **Up** from `~` to reach older root files and the bundled `.ELF` programs. Use **GemOS → Shutdown** at the end of a session.

The first start makes the system disk, `gemos.img`, which holds GemOS and your files; later starts, also of newer launchers, keep it. Every start puts the update floppy of that launcher's version in drive A: open **Apps → Version Manager** to see the installed version and install a newer GemOS or apps from the floppy, then restart. Apps installed from a floppy appear at the end of the Apps menu. How packages and floppies work: [docs/PACKAGES.md](docs/PACKAGES.md).

| Host | System disk |
| --- | --- |
| macOS | `~/Library/Application Support/GemOS/gemos.img` |
| Windows | `%LOCALAPPDATA%\GemOS\gemos.img` |
| Linux | `~/.local/share/GemOS/gemos.img` or `$XDG_DATA_HOME/GemOS/gemos.img` |

Launchers before 0.3.0 kept files in a separate `data.img`; 0.3.0 does not read it.

### Real hardware

GemOS targets Pentium-class PCs from the late 1990s (code for i586: Pentium, Pentium MMX, K6, K6-2) with a VESA 2.0 card that offers 800x600 or more in 32, 24 or 16 bits. While it starts, the kernel log runs on the screen; a kernel panic shows its reason and registers on a red screen. It has not run on a real machine yet; [docs/INSTALL.md](docs/INSTALL.md) describes how to put it on one, with the install CD, a CompactFlash card or the install floppy.

### Install from a CD or a floppy

`GemOS-*.iso` is the install CD: a legacy BIOS starts it as a floppy (El Torito floppy emulation), and GemOS opens **GemOS Setup**: choose an empty disk, confirm, and Setup copies the boot loader and the kernel from the CD to it and makes the rest of the disk GemFS; then the CD drive opens, and the next start comes from the disk. A newer release's CD updates GemOS through Version Manager. In QEMU: `qemu-system-i386 -m 128M -boot order=cd -drive file=disk.img,if=ide,format=raw -drive file=GemOS-0.3.0.iso,if=ide,index=2,media=cdrom,format=raw` with an empty `disk.img` of 16 MB or more. `GemOS-*-install.img` is the same installer on a floppy (`-boot order=ca`, `if=floppy`), `GemOS-*-update.img` the update floppy, a 1.44 MB FAT12 image with the system package. `GemOS-*.gpk` is the system package on its own: copy it to a FAT USB stick to update an installed GemOS with Version Manager. `SHA256SUMS.txt` covers all downloads. [docs/INSTALL.md](docs/INSTALL.md)

### QEMU resource use

The desktop opened a text file from Explorer and shut down at 13 MiB of guest RAM in 1280×800 and 17 MiB in 1920×1080. The full Explorer suite also passes with 32 MiB of guest RAM, 4 MiB of video RAM and a Pentium II profile in QEMU. The screen backbuffer takes about 3.9 MiB of guest RAM at 1280×800 and 7.9 MiB at 1920×1080. The system disk is 16 MiB: a 4 MiB boot area and 12 MiB of GemFS.

## What works now

### Boot and kernel foundations

- 2-stage bootloader on the system disk (INT 13h extensions, LBA, or CHS where a BIOS has none): the MBR keeps the partition table, the kernel (up to 4 MB) sits in front of the GemFS partition, its size and version come from a header in the image
- A20, E820 memory map, protected mode, kernel entry with a boot info block (boot drive, memory map, video mode)
- kernel-owned GDT for ring 0 / ring 3
- TSS, `ltr`, and `esp0` stack switching
- IDT, ISR / IRQ handling, PIC remap, PIT, RTC
- serial debug path

### Memory and execution

- heap and page frame pool sized from the E820 map: the kernel maps all the RAM up to 2 GB, gives the heap a quarter of it and programs the rest; it stops with a message if there is too little
- programs run at 0x80000000 with a 64 KB stack and a heap they grow and shrink with `SYS_memory`: `malloc` for C programs, `alloc` (Box, Vec, String) for Rust ones
- 32-bit legacy paging with 4 KB pages
- separate `CR3` per process
- shared supervisor-only kernel mapping as the transition model
- round-robin scheduler with an idle task and blocking waits; only ring 3 code is preempted, kernel code runs until it gives up the CPU
- syscalls run with interrupts on, and a long file read or write lets the GUI and other processes run between disk blocks while it keeps the file system to itself
- `process_t` / `task_t` split
- any exception raised in ring 3 kills and reaps only that process (NMI, double fault and machine check excepted); a kernel exception halts with a full register dump
- per-task x87/SSE state (FXSAVE/FXRSTOR on every task switch); interrupt handlers do not touch the FPU
- user code pages are read-only, also for the kernel (`CR0.WP`); data has its own segment
- a guard page under every kernel stack; a kernel stack overflow ends in the double fault handler (a separate hardware task) with a register dump
- heap blocks with magic values and a canary: double frees, overwritten headers and overruns are caught; small font allocations come from their own pool
- an ELF loader whose range checks cannot wrap around

### Desktop, drivers and storage

- VBE LFB graphics: the best mode from 1920x1080 down to 800x600 (32 bpp); the UI is drawn 2x on Full HD
- page flipping on the Bochs/QEMU adapter (BGA), memcpy to the framebuffer elsewhere; a mouse move that changes nothing else draws only the cursor, and a change in one window only that window's rectangle
- PS/2 keyboard and mouse
- TrueType font rendering
- window manager: new windows open between the topbar and the dock and cascade, dragging keeps the title bar reachable, text is clipped to its window
- windows resize from any edge or corner, with a double-arrow pointer that shows the direction, down to a smallest size; the maximize button fills the area between the topbar and the dock. Files, the Terminal and the Text Editor lay themselves out again for the new size
- graphite desktop with light windows, a rust-colored focus marker and a dock with window titles and icons
- Shutdown waits for the file system to finish writing. It turns the machine off with ACPI on QEMU and Bochs, or halts and says it is safe to turn it off
- Files starts in `~` (`/Home`). Its system context menu offers **Open**, **Rename**, **Copy** and **Delete** where they apply, or **New Folder**, **New Text File** and **Paste** on empty space. Enter opens the selected item, F2 renames it, Delete asks before deleting, and Ctrl+C and Ctrl+V copy and paste files and whole folders. Scroll with the scrollbar, arrow keys, Page Up, Page Down, Home or End
- ATA PIO with IDENTIFY, timeouts and error checks; without a data disk the system runs without a file system
- ATAPI CD drives (PIO, read only, eject) and ISO 9660: GemOS installs from its CD, and Version Manager reads packages from any CD
- PCI and USB sticks on an OHCI controller (read only, Bulk-Only mass storage) with FAT12/16/32: updates and apps from a stick made on a Mac, Windows or Linux
- GemFS v4 in the partition of the system disk (or on a whole disk), up to 128 GiB: a superblock with a checksum, a block bitmap, inodes and directories, files up to 2 GB read and written whole or a part at a time. A file system with room after it on its disk grows into it at mount. The kernel mounts only a disk with a valid superblock (v3 disks of GemOS 0.3 too), formats only in GemOS Setup and never writes to a disk it has not mounted; `tools/mkgemfs` makes and inspects disks on the host
- writes are ordered so that a crash keeps every file whole: at worst it leaves blocks and inodes that nothing uses, and the next mount frees them

### Userland transition

- Ring 3 (`CPL=3`)
- ELF32 static `ET_EXEC` loader
- `int 0x80` syscall layer
- safe copy helpers for user pointers
- hosted apps own their state and submit a text grid or a list of drawing commands. The kernel draws and clips the window contents
- hosted close requests and keyboard modifiers
- file read/write syscalls (`UTEXTEDIT.ELF` opens and saves files with them)

## Current architecture

GemOS is intentionally in a transition architecture:

- the desktop shell, WM, topbar, dock and window decorations remain in kernel space
- userland applications run as isolated processes with their own address spaces
- userland apps use syscalls for input, GemFS, a hosted window and its context menu

That is deliberate. GemOS is not trying to jump straight from “all apps in kernel space” to “full userspace GUI toolkit” in one rewrite.

```text
boot/ stage1 + stage2
        ↓
kernel core: interrupts, paging, heap, scheduler, ELF, syscalls
        ↓
drivers and graphics: VBE, PS/2, ATA, serial, fonts
        ↓
desktop shell: WM, topbar, dock, menus, kernel-hosted windows
        ↓
hosted app services: console/window surface, input delivery, file I/O
        ↓
userland apps: EXPLORER.ELF, UTERM.ELF, ABOUT.ELF, UTEXTEDIT.ELF
```

## Current userland

| App | State | What it proves |
| --- | --- | --- |
| `EXPLORER.ELF` | Usable | Rust file manager with its own graphical view, GemFS directory pages and system context menus |
| `SETUP.ELF` | New | GemOS Setup, in Rust: opens when GemOS starts from the install floppy, installs it on a disk and restarts |
| `VERSIONS.ELF` | New | Version Manager, in Rust: GemOS and the installed apps with their versions, and the packages on a USB stick, a CD or the FAT12 floppy in drive A to install or update |
| `UTERM.ELF` | Usable | Real Ring 3 terminal with input, output and hosted-window lifecycle; in a window of any size the prompt stays on the last row and long lines wrap |
| `ABOUT.ELF` | Stable | Small polished userland app with timed updates and clean close flow |
| `UTEXTEDIT.ELF` | Usable | Text Editor: wraps text at the width of its window, opens and saves text files up to 128 KB on GemFS, selects with Shift and the mouse, cuts, copies and pastes, undoes and redoes, finds text (Ctrl+F, Ctrl+G), starts its file prompts at `~/`, and asks before unsaved changes are lost |

### Rust applications

The Rust SDK gives `no_std` programs typed access to console and graphical windows, input, system context menus and GemFS. Rust compiles each program to a static x86 ELF32 using `core`. GemOS supplies the startup code, syscall bindings and panic handler. A panic appears in the serial log and ends the application process. [Rust SDK](userland/rust/gemos.rs)

With the build tools below and a Rustup-managed compiler, run the demo in QEMU.

```bash
rustup toolchain install 1.100.1 --profile minimal --target i586-unknown-linux-gnu
make run-rust RUSTC='rustc +1.100.1'
```

Open **Apps → Files**, go **Up**, and double-click `RUSTDEMO.ELF`. The demo reads a GemFS text file, displays it, and saves a copy on the demo disk. Press **Esc** or click **X** to close it. Press **P** to try a panic, then reopen the app. QEMU writes to a temporary overlay for this session.

`make test-rust RUSTC='rustc +1.100.1'` runs the same ELF on Pentium II, QEMU32, Intel Nehalem and AMD Opteron profiles. It checks console input, recovery after a panic and the saved file. GitHub Actions includes these results in **PR checks**.

## Build, run and debug

### Tooling

- `nasm`
- `qemu-system-i386`
- an `i686-elf-*` or `x86_64-elf-*` cross toolchain, or a host `gcc`/`binutils` that accepts `-m32` (the Makefile and CI can use the host compiler)
- Rust with the `i586-unknown-linux-gnu` target for `EXPLORER.ELF`
- Python 3 for the smoke test

On macOS:

```bash
brew install nasm qemu i686-elf-gcc
```

On Debian/Ubuntu (host `gcc -m32` fallback):

```bash
sudo apt-get install nasm qemu-system-x86 gcc
```

Select the Rust toolchain used in CI. Prebuilt releases run through QEMU with their Explorer already compiled.

```bash
rustup toolchain install 1.100.1 --profile minimal --target i586-unknown-linux-gnu
export RUSTUP_TOOLCHAIN=1.100.1
```

Build, test and run GemOS.

```bash
make all          # build/gemos.img (system disk), build/update.img (update floppy),
                  # build/install.img (install floppy) and build/gemos.iso (install CD)
tools/smoke.sh    # build, boot headless in QEMU, start UTERM/ABOUT/UTEXTEDIT, resize and
                  # maximize windows, shut down
tools/smoke.sh --editor   # UTEXTEDIT with files: save as, reopen from Files,
                          # the unsaved-changes question, a refused save over a program
tools/smoke.sh --explorer # context menus, Home, rename and double-click after reboot
tools/smoke.sh --packages # Version Manager: a new kernel from a USB stick, an app from a CD, restart
tools/smoke.sh --install  # GemOS Setup: install from the floppy on an empty disk, restart
tools/smoke.sh --install-cd # the same from the install CD on a Toshiba-like PC (Pentium, 2 MB VRAM)
tools/smoke.sh --stress   # 25 cycles of opening, typing into and closing them
tools/smoke.sh --matrix   # smoke test on 32/64/256 MB, no GemFS partition, 4 MB VRAM,
                          # partitions without GemFS that must stay unchanged, a second boot,
                          # a slow disk, a machine without ACPI, a disk after a crash,
                          # a disk with room after GemFS (it grows into it, twice)
tools/smoke.py --upgrade-from OLD/build/gemos.img  # an older GemOS updates itself from
                          # a USB stick to this build; the smoke test runs on the result
tools/smoke.sh --selftest # kernel self-test image: heap, ELF loader, GemFS, FPU, every ring 3
                          # exception; boots twice on the same disks
make run          # QEMU window with build/disk.img, which keeps its files between runs
make run FLOPPY=build/update.img    # ... with a floppy in drive A
make run-cd       # install GemOS from build/gemos.iso onto an empty disk, then start it
make run-setup    # the same from build/install.img
tools/mkiso ls build/gemos.iso      # ISO 9660 CDs, with or without the install floppy
tools/mkstick ls stick.img          # USB stick images: FAT32 in an MBR partition
tools/mkgemfs ls build/disk.img /   # list, cat, put, mkdir, rm, check on the host
tools/mkgpk info build/GEMOS.GPK    # packages: system, app, info
tools/mkfloppy ls build/update.img  # FAT12 floppies with files
```

`tools/smoke.sh` reports each check and saves serial logs and screenshots under `build/`. GitHub Actions runs smoke, the editor, package, install (floppy and CD) and Explorer tests, stress, the boot matrix and the kernel self-tests on pushes, pull requests and merge-queue checks. The Explorer suite covers 1920×1080 and a 1280×800 configuration with 32 MB RAM, 4 MB VRAM, a Pentium II CPU without FXSR and throttled disk writes. Each job uploads its logs and screenshots.

### Build the release packages

Package the same system disk, floppies and install CD you tested with QEMU (`make all` builds the CD with `tools/mkiso`).

```bash
make all
python3 tools/package_qemu.py --version dev
python3 tools/test_qemu_package.py
```

Actions packages the boot image from the smoke and editor job. The launchers run on macOS arm64, Windows x64 and Linux runners, with a second boot that checks the system disk. Linux also installs GemOS from the packaged install CD. Green **PR checks** publishes the tested packages as a run artifact. Pushing a `v` tag also publishes the assets as a GitHub prerelease after the checks pass.

`make selftest` builds `build/selftest/gemos.img`, a kernel with `kernel/selftest.c`: it checks that heap corruption is detected, that broken ELF files are rejected, that every exception a ring 3 program can raise ends only that program and that each task keeps its FPU state. `MEMTEST.ELF` grows and shrinks its heap, uses `malloc`, `realloc`, `aligned_alloc` and `calloc`, takes all the RAM it can get and gives it back. It exercises GemFS (directories, a 100 KB file, a 9 MB file written whole and in parts, replacing, a failed write, errors, recursive delete) and runs `FILETEST.ELF`, an 83 KB program started from GemFS that writes and reads files through the syscalls and must be refused when it tries to overwrite `UTERM.ELF`. With disk writes slowed down, `LONGIO.ELF` checks long file syscalls: the clock, other tasks and the GUI loop go on during one, three processes share two files without seeing half of a write, and a process killed half way through a write leaves the file as it was. The harness boots it twice on the same disks, so the second boot checks what the first one wrote. Last, it overflows its own kernel stack on purpose to show the guard page at work.

Run under GDB:

```bash
make debug
```

Then in another shell:

```bash
i686-elf-gdb build/kernel.elf
target remote :1234
```

## Repo map

```text
boot/       stage1 + stage2 boot chain
kernel/     kernel core, scheduler, paging, ELF, syscalls, WM
drivers/    hardware drivers
apps/       kernel-space apps and desktop launchers
userland/   user-space binaries, runtime and shared helpers
include/    freestanding C headers and the userland ABI (include/gemos)
lib/        freestanding support code
assets/     system font (Inter) and its license
tools/      QEMU tests, release packaging, and mkgemfs (GemFS disks on the host)
docs/       GitHub Pages site, the code audit and the GemFS format
```

## Roadmap

[docs/ROADMAP.md](docs/ROADMAP.md) (in Polish) plans the stages up to GemOS 1.0. The stages of the [September 2026 code audit](docs/AUDIT-2026-09.md) (section 8.2) are done; 0.3 brought the system disk, packages, the install CD and USB sticks, and 0.4 all the RAM, big files and whole disks. Next, one stage at a time:

- 0.5 Canvas: windows with their own pixels, and Paint
- 0.6 Photos: files from USB sticks, PNG and JPEG, a photo viewer
- 0.7 A laptop for every day: power off (ACPI/APM), battery, task manager, system information, settings
- 0.8 Polish letters: keyboard, UTF-8 text and names
- 0.9 The rich-text editor
- 0.10 More hardware: UHCI, USB hubs, a CD that boots without floppy emulation
- 1.0 Stabilization and the first release without the "test" label

A game and sound can come at any point after 0.5.

## Out of scope right now

Not planned before 1.0:

- POSIX compatibility
- `fork/exec`
- dynamic linking
- a large userspace GUI toolkit
- TCP/IP and network cards
- writing to USB sticks
- SMP, 64-bit, a higher-half kernel rewrite
- moving the entire desktop stack to userspace in one jump

## Links

- Project site: http://gemos.maksu.online
- Wiki: https://github.com/Maksu2/GemOS/wiki
- Repository: https://github.com/Maksu2/GemOS

## License

GemOS is released under the MIT License, see [LICENSE](LICENSE).

The bundled system font `assets/font.ttf` is [Inter](https://github.com/rsms/inter) 4.001, © The Inter Project Authors, licensed under the SIL Open Font License 1.1, see [assets/OFL.txt](assets/OFL.txt).
