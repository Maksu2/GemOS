# GemOS roadmap

As of 1 January 2027: [2.0](#20-a-new-look-from-scratch) is on `main`, runs on the Toshiba and is going out as a release. It includes the fixes of 1.1.1, which had no release of its own. This roadmap replaces the order of work of the [audit](AUDIT-2026-09.md) (§8.2), whose stages 0–5 are done. Before it starts, every stage gets a detailed plan of its own, and it begins only when the author accepts it.

## Where we are going

**GemOS 1.0** was to be a system for small everyday things on the Toshiba Satellite 2060CDS and on a typical PC of 1995–2002 (a Pentium or K6, 16 MB of RAM or more, a VBE card, an IDE disk). You can use it to:

- write texts with Polish letters, also with formatting;
- draw;
- look at photos brought on a USB stick;
- manage files and programs;
- update the system and programs from a USB stick;
- turn the computer off normally.

All of that has been there since 1.1. The goal now is a system that is **useful** day to day; the candidates are in [what comes next](#what-comes-next). Other ideas wait in [the parking lot](#the-parking-lot).

## How we work

Every stage goes through the same cycle:

1. **The plan of the stage.** The goal in one sentence, the scope, what we leave out and a list to check on the Toshiba. Code is written only when the author accepts it.
2. **Code and tests in QEMU.** One branch and one PR per stage. Tests in the harness and CI, with an update from the previous version.
3. **The release.** A merge, then a tag `vX.Y.0`, pushed by the author. CI publishes the release with the package `GemOS-*.gpk`.
4. **The Toshiba.** The package goes on a USB stick (FAT), then Versions, Update, a restart and the stage's checklist.
5. **Fixes.** What the hardware shows goes into `X.Y.1`: fixes only, no new features.
6. **A review of the roadmap.** We tick the stage off, check the order and look at the parking lot.

The rules:

- **One stage at a time.** An idea that comes up meanwhile goes to the parking lot, not into the current stage. The exception: hardware forces a change (like the dead CD drive in 0.3). Then we change the roadmap openly, here.
- **A foundation comes together with the first program that needs it.** Nothing is built in advance: the canvas came with Paint, the decoders with the photo viewer.
- **Universal.** The system detects the hardware and sizes itself. The Toshiba is a test case, not a specification.
- **An update always works.** A disk of the previous version updates over USB and keeps the user's files. CI checks it at every stage.
- **Our own code.** No libraries from outside; only `core` and `alloc` of the Rust toolchain are allowed. We write formats (PNG, JPEG, BMP) ourselves. An exception needs the author's decision.

## Where we are

| Version | What it brought |
|---|---|
| 0.1 (27 Nov) | the foundation from the audit: boot, memory from E820, concurrency, GemFS v3, the desktop, Terminal, editor, Files in Rust; releases for QEMU |
| 0.2 (28 Nov) | resizing and maximizing windows, Files with copying and deleting, an editor with selection, a clipboard and undo |
| 0.3 (29 Nov) | the system disk, GPK packages and Version Manager, installing from a CD, USB sticks (OHCI), i586 code, 16/24 bpp screens. **The first start on the Toshiba (30 Nov).** |
| 0.4 (30 Nov, PR #17) | all RAM up to 2 GB, `malloc` and Rust `alloc` in programs, files up to 2 GB, disks up to 128 GiB, GemFS grows into free room |
| 0.5 (3 Dec) | the canvas, a window with its own pixels, and Paint |
| 0.6 (3 Dec) | USB sticks in Files, our own PNG and JPEG decoders, a photo viewer |
| 0.7 (3 Dec) | power off through ACPI and APM, Task Manager, hardware information, clock, wallpaper, the start-up log on disk |
| 0.8 (3 Dec) | Polish letters: keyboard, UTF-8 in files and names |
| 0.9 (3 Dec) | Rich Text as a separate package with eight fonts; in 0.9.1 UHCI, hubs and a CD without floppy emulation |
| 1.0-rc1 (3 Dec) | copying in the background with cancelling, drawing in bands |
| 1.1 (11 Dec, PR #18 and #20) | the bottom taskbar, Start, flat windows and new icons |
| 1.1.1 (23 Dec, PR #21) | fixes: the loader, reading after a bad sector, first clicks, letters, tests |
| 2.0 (1 Jan, PR #22) | a new look from scratch, in Polish and English |

## 2.0: a new look from scratch

**Goal:** the whole system in a new, calm look, in Polish and English. The reference is [the mock-ups accepted by the author](design/README.md).

**State (1 January 2027):** done and tested in QEMU. The author installed 2.0 on the Toshiba: it works, looks good, starts with the USB stick plugged in, and the processor is not fully loaded. Done: the desktop, all the programs, Settings, the installer, Polish and English, one clipboard, and the Open and Save sheets. [INTERFACE.md](INTERFACE.md) describes how it works.

**Different from the plan:** the kernel draws and highlights controls, but programs lay out their windows themselves; there is no separate layout engine.

**Remarks from the Toshiba:** the start takes long and shows raw logs meanwhile. A start-up screen with the gem and the current step was in the plan of 2.0 and was not built. Small text is hard to read on its DSTN panel.

## What comes next

The author has not chosen yet. A new website, with GemOS running in the browser, waits: the system itself comes first. The candidates:

1. **Comfort of use.** A USB mouse with a wheel, writing to USB sticks, a bin and search in Files, and faster disk writes. Today no text, drawing or log can be carried off the Toshiba. Copying 1 MB from a stick takes 262 FLUSH CACHE commands (measured in QEMU on 21 December), where three or four per file would do.
2. **Network and a browser.** Our own browser for pages that are mostly text, without a helper server, over HTTPS. The Toshiba gets a wired CardBus card with an RTL8139. First a driver for the CardBus socket, which needs the list of PCI devices back. The prototype (RTL8139 in QEMU, DHCP, downloading a file) is on the branch `codex/1.2-network`. It uses the lwIP library, so the author first decides whether the network and encryption may come from libraries.
3. **Sound and music.** First find out which sound chip the Toshiba has, then a driver and a player.
4. **A game of our own,** in 3D, drawn by the processor: driving through mountains at night.
5. **A first impression:** see the nice start in the parking lot, and letters that read well on a DSTN panel.

A programming language for GemOS was turned down on 23 December.

## Done: scope and decisions

Kept for memory. The details of each part are in its own document.

- **0.5, the canvas.** A window with a pixel buffer in the program's memory, of which the kernel moves only the changed rectangle to the screen; key presses and releases, mouse movement and a clock for animation; drawing in the C and Rust SDKs; 24-bit BMP; Paint. Left out: layers, selecting and cropping. [CANVAS.md](CANVAS.md)
- **0.6, photos.** The whole FAT with subfolders and long names, copied to GemFS, the stick read only. Our own PNG with inflate and baseline JPEG, large photos decoded straight into a reduced size. Left out: HEIC and progressive JPEG. [PHOTOS.md](PHOTOS.md), [USB-FILES.md](USB-FILES.md)
- **0.7, a laptop for every day.** Power off through ACPI S5 with APM in reserve and a screen for turning it off by hand; Task Manager; information about the system; setting the clock; a wallpaper from a picture; the log of the last start on disk, up to 16 KiB.
- **0.8, Polish letters.** The Polish programmer's layout (AltGr), UTF-8 in text files and GemFS names, a console grid with characters outside ASCII, long FAT names. The BIOS font of the start-up console stays without them. [UTF8.md](UTF8.md)
- **0.9, an editor with formatting.** A new Rust program next to the plain editor, eight fonts in sizes 5–100, saved as a subset of RTF. The fonts are files on GemFS, not in the kernel. [RICH-TEXT.md](RICH-TEXT.md)
- **0.9.1, wider hardware.** UHCI (Intel and VIA, most PCs of the time), USB hubs and an install CD without floppy emulation. [HARDWARE-091.md](HARDWARE-091.md)
- **1.0-rc1, stabilization.** GemFS operations in the background, cancelling a copy, rendering in bands. [STABILITY-RC.md](STABILITY-RC.md)
- **1.1, the redesign.** A bottom taskbar with Start in place of the top bar and dock, flat windows, shared controls and a new Files. 2.0 replaced its look.
- **1.1.1, fixes.** The loader has time limits, names each step and comes with the update ([PACKAGES.md](PACKAGES.md#the-loader)); the disk works on after an unreadable sector; the first clicks after a start are not lost; the clock does not slow down in QEMU; letters have no gaps where strokes overlap; nine feature tests moved into CI, with updates from 1.0.0-rc1 and 1.1.0.

## Limits to remember

- **Toshiba Satellite 2060CDS:**
  - AMD K6-2 366 MHz without CMOV, about 160 MB of RAM;
  - S3 ViRGE/MX 2 MB, so 800×600×32 on a slow DSTN screen;
  - USB through an NEC OHCI, a BIOS with ACPI.
  - The CD drive is dead, and the BIOS does not start from USB. Updates come only as a GPK on a USB stick. If a new loader fails after an update, starting with Shift helps. If the kernel fails, the way out is to move the disk to another computer and install from the CD.
- **We do not use floppies.** Installing is from the CD, updates over USB. Since 0.9.1 the CD starts with El Torito without emulation. The boot area of the disk limits the size of the kernel (4,161,024 bytes). BIOS compatibility and the earlier limits of packages are in [the hardware document](HARDWARE-091.md).
- **A change of the ABI breaks old program packages**, as in 0.4. The plan of a stage says so openly.
- **Limits of formats:** RAM over 2 GB unused, disks up to 128 GiB (LBA28).

## The parking lot

Ideas without a place in the plan. They come back at a review of the roadmap or when the author asks.

- **A nice start:** the gem and the current step instead of logs, with the logs under a key and on an error. First measure on the Toshiba where the time goes, and shorten what can be shortened.
- A mail program (IMAP and SMTP), once there are a network and encryption.
- An offline encyclopedia, a calculator, a calendar, ZIP files, a spreadsheet.
- A USB keyboard, and EHCI (USB 2.0).
- DMA on IDE (a faster disk), LBA48 (disks over 128 GiB).
- Faster writes to screen memory (write-combining), if a measurement on the Toshiba shows that it is the brake.
- Layers, selecting and cropping in Paint.
- A shell in userland, a GUI in userland.
- Optional dragging of windows by their outline, after measurements on physical hardware.
- Dropping floppies from releases (the image inside the CD stays).
- Not planned: SMP, 64 bits, RAM over 2 GB, A/B kernel slots (the author turned them down on 28 November).
