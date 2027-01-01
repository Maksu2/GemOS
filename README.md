<div align="center">
  <h1>GemOS</h1>
  <p><strong>A desktop operating system written from scratch, for PCs of the late 1990s</strong></p>
  <p>
    <a href="https://github.com/Maksu2/GemOS/releases"><img alt="Download GemOS" src="https://img.shields.io/badge/Download-GemOS-0E7A5F?style=for-the-badge&logo=github"></a>
    <a href="https://github.com/Maksu2/GemOS/actions/workflows/ci.yml"><img alt="CI" src="https://img.shields.io/github/actions/workflow/status/Maksu2/GemOS/ci.yml?branch=main&style=for-the-badge&label=CI"></a>
    <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/License-MIT-595751?style=for-the-badge"></a>
  </p>
  <img src="docs/assets/screenshots/release-desktop.png" alt="The GemOS 2.0 desktop: Files and the Editor open on emerald, with the dock at the bottom" width="900">
</div>

GemOS is not a Linux distribution. The bootloader, the kernel, the file system, the drivers, the window manager and the programs are its own code, in C, assembly and Rust, without external libraries.

- **It runs on a real laptop:** a Toshiba Satellite 2060CDS with a 366 MHz AMD K6-2. It also runs in QEMU on a Mac, Windows or Linux.
- **It has a complete desktop:** a dock, Start with search, windows, six colours, light and dark, in Polish and English.
- **It comes with programs:** Files, Editor, Rich Text, Paint, Photos, Terminal, Tasks, Settings and Versions.
- **It is small:** the desktop with Files and the Editor open runs in 11 MiB of RAM.
- **It installs and updates itself:** from a CD onto an empty disk, then from a USB stick.

It is a hobby system: there is no network, no sound and no writing to USB sticks yet. Keep copies of files that matter to you.

**Contents:** [Try it](#try-it) · [Using GemOS](#using-gemos) · [On a real PC](#on-a-real-pc) · [Programs](#programs) · [How it works](#how-it-works) · [Build and test](#build-and-test) · [Roadmap](#roadmap) · [Documentation](#documentation)

## Try it

Download the ZIP for your computer from [Releases](https://github.com/Maksu2/GemOS/releases), extract it and start the launcher. GemOS opens in a QEMU window and does not touch your own disks.

| Computer | Download | Start |
| --- | --- | --- |
| Apple Silicon Mac | `GemOS-Apple-Silicon-*.zip` | Double-click `RunGemOS.command` |
| Windows x64 | `GemOS-Windows-x64-*.zip` | Double-click `RunGemOS.bat` |
| Linux | `GemOS-Linux-*.zip` | Run `./RunGemOS.sh` |

GemOS starts in Polish. For English, open **Ustawienia → Język** (Settings → Language).

<details>
<summary>QEMU: what the launchers install, and when Windows hangs</summary>

The Mac launcher installs QEMU through Homebrew when needed. The Windows launcher uses an existing QEMU or installs the tested QEMU 11.1.0 build (2026-08-11) through WinGet. The 2026-12-05 Windows build hung on our runner before the guest started. If yours hangs, use the [tested Windows installer](https://qemu.weilnetz.de/w64/2026/qemu-w64-setup-20260811.exe) or set `QEMU` to the path of a working `qemu-system-i386.exe` before launching. Linux uses the distribution's QEMU with desktop display support: on Debian or Ubuntu install `qemu-system-x86` and `qemu-system-gui`.

</details>

## Using GemOS

- Click the gem in the dock, or press **Ctrl+Esc**, for Start, and type to search it.
- **Files** opens in your home folder. Type to filter the list. Right-click empty space for a new folder or text, or an item to open, rename, copy or delete it. **F2**, **Delete**, **Ctrl+C** and **Ctrl+V** work too.
- Double-click a text, a picture or an `.rtf` document to open it in its program.
- Drag an edge or a corner of a window to resize it. The maximize button fills the desktop, and a second click gives the old size back.
- Finish with **Start → Shut down**.

The first start makes the system disk, `gemos.img`, which holds GemOS and your files. Later starts keep it, also those of newer launchers.

| Computer | System disk |
| --- | --- |
| macOS | `~/Library/Application Support/GemOS/gemos.img` |
| Windows | `%LOCALAPPDATA%\GemOS\gemos.img` |
| Linux | `~/.local/share/GemOS/gemos.img` or `$XDG_DATA_HOME/GemOS/gemos.img` |

**To update**, start the newer launcher, open **Start → Versions**, install the offered GemOS and restart. The launcher puts the update floppy of its version in drive A. Rich Text is a separate package. How packages work: [docs/PACKAGES.md](docs/PACKAGES.md).

Launchers before 0.3.0 kept files in a separate `data.img`, which newer ones do not read.

## On a real PC

GemOS targets PCs from about 1995 to 2002: a Pentium, Pentium MMX, K6 or newer, an IDE disk, and a VESA 2.0 graphics card that offers 800×600 or more in 32, 24 or 16 bits. It has run on the Toshiba since 30 November 2026 and has been updated there from a USB stick. Other machines are untested.

**Install.** Burn `GemOS-*.iso` to a CD and start from it. In GemOS Setup choose a disk and confirm. **Setup erases the chosen disk.** It opens the CD drive when it is done, and the next start comes from the disk. `GemOS-*-install.img` is the same installer on a floppy.

**Update.** Extract `GemOS-*-usb-update.zip` onto a FAT USB stick, plug it in, open **Versions**, update GemOS and then Rich Text, take the stick out and restart.

While GemOS starts, its log runs on the screen. A kernel panic shows its reason and registers on a red screen. Full instructions, also for a CompactFlash card: [docs/INSTALL.md](docs/INSTALL.md).

<details>
<summary>All files of a release</summary>

| File | What it is |
| --- | --- |
| `GemOS-Apple-Silicon-*.zip`, `GemOS-Windows-x64-*.zip`, `GemOS-Linux-*.zip` | Launchers for QEMU with the system disk and the update floppy inside |
| `GemOS-*.iso` | Install CD (El Torito, no emulation); its `GEMOS.GPK` also updates an installed GemOS |
| `GemOS-*-install.img` | Install floppy |
| `GemOS-*-update.img` | Update floppy: FAT12, 1.44 MB, with the system package |
| `GemOS-*-usb-update.zip` | GemOS and Rich Text packages for a USB stick |
| `GemOS-*.gpk`, `GemOS-*-rich-text.gpk` | The same packages on their own |
| `SHA256SUMS.txt` | Checksums of all the files |

To install from the CD in QEMU, make an empty `disk.img` of 16 MB or more and run:

```bash
qemu-system-i386 -m 128M -boot order=cd -drive file=disk.img,if=ide,format=raw -drive file=GemOS-v2.0.0.iso,if=ide,index=2,media=cdrom,format=raw
```

</details>

## Programs

| Program | What it does |
| --- | --- |
| **Files** | Folders and files, USB sticks and CDs, copying in the background |
| **Editor** | Plain text up to 128 KB, with undo, find and the shared clipboard |
| **Rich Text** | Eight fonts, sizes 5–100 pt, bold, italic, underline and strikethrough, saved as RTF ([docs](docs/RICH-TEXT.md)) |
| **Paint** | Brush, shapes, bucket and twelve colours; opens BMP, PNG and JPEG, saves BMP and PNG ([docs](docs/CANVAS.md)) |
| **Photos** | PNG and JPEG, zoom, rotation, the pictures of a folder one after another, wallpaper ([docs](docs/PHOTOS.md)) |
| **Terminal** | A few commands in a window; a test bed more than a shell |
| **Tasks** | Running programs, memory and processor load, ending a program |
| **Settings** | Colour, light or dark, wallpaper, date and time, language, this computer |
| **Versions** | Installed versions, and packages to install from a USB stick, a CD or a floppy |
| **Log** | The system log, live |
| **Setup** | Installs GemOS; opens by itself from the install CD or floppy |

Tasks, Settings and the Log belong to the kernel. The others run as isolated ring 3 processes.

## How it works

### Architecture

A monolithic 32-bit kernel draws the desktop, and programs run as separate processes:

- the window manager, the dock, Start and the window frames are in the kernel
- most programs run as isolated processes with their own address spaces
- they use syscalls for input, files, a window and its menu

```text
boot/ stage1 + stage2
        ↓
kernel core: interrupts, paging, heap, scheduler, ELF, syscalls
        ↓
drivers and graphics: VBE, PS/2, ATA, ATAPI, USB, serial, fonts
        ↓
desktop shell: WM, dock, Start, menus, kernel-hosted windows
        ↓
hosted app services: console/window/canvas surface, input delivery, file I/O
        ↓
programs: Files, Editor, Terminal, Paint, Photos, Rich Text, Versions
```

### Boot and kernel foundations

- 2-stage bootloader on the system disk (INT 13h extensions, LBA, or CHS where a BIOS has none): the MBR keeps the partition table, the kernel (up to 4 MB) sits in front of the GemFS partition, its size and version come from a header in the image
- an update brings its loader along: the new stage 2 goes next to the old one and one sector switches to it; Shift at the start uses the previous one
- A20, E820 memory map, protected mode, kernel entry with a boot info block (boot drive, memory map, video mode); every step has a time limit and says its name first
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

- VBE LFB graphics: the best mode from 1920x1080 down to 800x600, in 32, 24 or 16 bits; the UI is drawn 2x on Full HD
- page flipping on the Bochs/QEMU adapter (BGA), memcpy to the framebuffer elsewhere; a mouse move that changes nothing else draws only the cursor, and a change in one window only that window's rectangle
- PS/2 keyboard (US, with Polish letters on AltGr) and mouse
- antialiased letters baked on the host for each size (Hanken Grotesk, JetBrains Mono), UTF-8 text
- a dock with Start (search over apps, packages, recent files and shutting down), pinned and running programs, and a clock; six colours, light or dark, Polish or English, changed live and kept on the disk; a wallpaper from any picture
- the system's own sheets for questions, Open and Save as, and one clipboard for all programs
- window manager: new windows open above the dock and cascade, dragging keeps the title bar reachable, text is clipped to its window
- windows resize from any edge or corner, with a double-arrow pointer that shows the direction, down to a smallest size; the maximize button fills the desktop above the dock. Files, the Terminal and the Editor lay themselves out again for the new size
- canvas windows, whose programs draw their own pixels: Paint, Photos and Rich Text
- Shut down waits for the file system to finish writing and turns the machine off with ACPI (S5 from the BIOS's tables) or APM, or halts and says it is safe to turn it off
- Files starts in `~` (`/Home`). Its system context menu offers **Open**, **Rename**, **Copy** and **Delete** where they apply, or **New folder**, **New text** and **Paste** on empty space. Enter opens the selected item, F2 renames it, Delete asks before deleting, and Ctrl+C and Ctrl+V copy and paste files and whole folders, also from a USB stick, in the background. Scroll with the scrollbar, arrow keys, Page Up, Page Down, Home or End
- ATA PIO with IDENTIFY, timeouts and error checks; without a data disk the system runs without a file system
- ATAPI CD drives (PIO, read only, eject) and ISO 9660: GemOS installs from its CD, and Version Manager reads packages from any CD
- PCI and USB sticks on an OHCI or UHCI controller, also behind hubs (read only, Bulk-Only mass storage), with FAT12/16/32: files, updates and apps from a stick made on a Mac, Windows or Linux
- GemFS v4 in the partition of the system disk (or on a whole disk), up to 128 GiB: a superblock with a checksum, a block bitmap, inodes and directories, files up to 2 GB read and written whole or a part at a time. A file system with room after it on its disk grows into it at mount. The kernel mounts only a disk with a valid superblock (v3 disks of GemOS 0.3 too), formats only in GemOS Setup and never writes to a disk it has not mounted; `tools/mkgemfs` makes and inspects disks on the host
- writes are ordered so that a crash keeps every file whole: at worst it leaves blocks and inodes that nothing uses, and the next mount frees them

### Programs and the kernel

- Ring 3 (`CPL=3`)
- ELF32 static `ET_EXEC` loader
- `int 0x80` syscall layer
- safe copy helpers for user pointers
- hosted apps own their state and submit a text grid or a list of drawing commands. The kernel draws and clips the window contents
- hosted close requests and keyboard modifiers
- file read/write syscalls, whole files or a part at a time

### Rust applications

The Rust SDK gives `no_std` programs typed access to console and graphical windows, input, system context menus and GemFS. Rust compiles each program to a static x86 ELF32 using `core`. GemOS supplies the startup code, syscall bindings and panic handler. A panic appears in the serial log and ends the application process. [Rust SDK](userland/rust/gemos.rs)

With the build tools below and a Rustup-managed compiler, run the demo in QEMU.

```bash
rustup toolchain install 1.100.1 --profile minimal --target i586-unknown-linux-gnu
make run-rust RUSTC='rustc +1.100.1'
```

Open **Files → System** and double-click `RUSTDEMO.ELF`. The demo reads a GemFS text file, displays it, and saves a copy on the demo disk. Press **Esc** or click **X** to close it. Press **P** to try a panic, then reopen the app. QEMU writes to a temporary overlay for this session.

`make test-rust RUSTC='rustc +1.100.1'` runs the same ELF on Pentium II, QEMU32, Intel Nehalem and AMD Opteron profiles. It checks console input, recovery after a panic and the saved file. GitHub Actions includes these results in **PR checks**.

## Build and test

### Tooling

- `nasm`
- `qemu-system-i386`
- an `i686-elf-*` or `x86_64-elf-*` cross toolchain, or a host `gcc`/`binutils` that accepts `-m32` (the Makefile and CI can use the host compiler)
- Rust with the `i586-unknown-linux-gnu` target for the Rust apps
- Python 3 for the tests and the disk tools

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
tools/smoke.sh    # build, boot headless in QEMU, open the programs, resize and
                  # maximize windows, shut down
tools/smoke.sh --editor   # the Editor with files: save as, reopen from Files,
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
tools/test_loader.py --old-image OLD/build/gemos.img  # the loader: no keyboard controller,
                          # A20 off, its update, Shift, cut short and with a failing disk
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

`tools/smoke.sh` reports each check and saves serial logs and screenshots under `build/`. The other `tools/test_*.py` cover one feature each: Settings and Tasks, wallpaper and the boot log, Paint, Photos, USB sticks, Rich Text, drawing with a slow disk, upgrades. GitHub Actions runs all of them, stress, the boot matrix, the kernel self-tests and updates from older versions on pushes, pull requests and merge-queue checks. The Explorer suite covers 1920×1080 and a 1280×800 configuration with 32 MB RAM, 4 MB VRAM, a Pentium II CPU without FXSR and throttled disk writes. Each job uploads its logs and screenshots.

### Build the release packages

Package the same system disk, floppies and install CD you tested with QEMU (`make all` builds the CD with `tools/mkiso`).

```bash
make all
python3 tools/package_qemu.py --version dev
python3 tools/test_qemu_package.py
```

Actions packages the boot image from the smoke and editor job. The launchers run on macOS arm64, Windows x64 and Linux runners, with a second boot that checks the system disk. Linux also installs GemOS from the packaged install CD. Green **PR checks** publishes the tested packages as a run artifact. Pushing a `v` tag also publishes the assets as a GitHub release after the checks pass.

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
assets/     baked letters, the Polish and English texts, Rich Text's fonts, licences
tools/      QEMU tests, release packaging, and mkgemfs (GemFS disks on the host)
docs/       GitHub Pages site, the code audit and the GemFS format
```

## Roadmap

The plan is in [docs/ROADMAP.md](docs/ROADMAP.md), in Polish. The system itself comes first now: making it more useful day to day. The ideas being weighed:

- a USB mouse, with a wheel
- writing to USB sticks, a bin and search in Files
- a start-up screen in place of the log, and letters that read well on old passive-matrix (DSTN) panels
- network, with a small browser for pages that are mostly text
- sound and music
- a game of its own

Not planned: 64 bits, several processors, POSIX compatibility and dynamic linking.

## Documentation

| Document | About |
| --- | --- |
| [INSTALL](docs/INSTALL.md) | Installing on a PC or in QEMU |
| [PACKAGES](docs/PACKAGES.md) | The system disk, packages, updates and the loader |
| [GEMFS](docs/GEMFS.md) | The file system's format |
| [INTERFACE](docs/INTERFACE.md) | How the desktop and the programs are drawn |
| [CANVAS](docs/CANVAS.md), [PHOTOS](docs/PHOTOS.md), [RICH-TEXT](docs/RICH-TEXT.md) | The larger programs |
| [USB-FILES](docs/USB-FILES.md), [UTF8](docs/UTF8.md) | USB sticks in Files, Polish letters |
| [AGENTS](AGENTS.md) | The most detailed description of the code, in Polish |

Project site: http://gemos.maksu.online

## License

GemOS is released under the MIT License, see [LICENSE](LICENSE).

The letters in `assets/ui.gfb` are baked from [Hanken Grotesk](https://github.com/marcologous/hanken-grotesk) and [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono), © their authors, under the SIL Open Font License 1.1, see [assets/OFL.txt](assets/OFL.txt).
