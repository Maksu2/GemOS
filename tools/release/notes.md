GemOS is a 32-bit x86 desktop OS. This test release includes the graphite desktop, a labelled dock, Files, a file manager written in Rust that runs as a user program (it creates folders and text files, renames, copies, pastes and deletes entries on GemFS), and a text editor with mouse and keyboard selection, cut, copy and paste, undo and redo, find, and files up to 128 KB. Windows resize from any edge or corner, and the maximize button works in Files, the Terminal and the editor, which wraps its text to the window's width. Clicks, opening and closing windows redraw only what changed, which keeps the desktop responsive under QEMU's software emulation. Since 0.3.0, GemOS starts from one system disk (boot area and GemFS), and **Apps → Version Manager**, written in Rust, shows the installed version and apps and installs GemOS updates and apps from a USB stick, a CD or a FAT12 floppy in drive A. The install CD (or the install floppy) starts **GemOS Setup**, which installs GemOS on an empty disk. New in 0.4.0: GemOS uses all the RAM the BIOS reports, up to 2 GB, and programs take memory as they need it (`malloc` in C, `Box`, `Vec` and `String` in Rust). Files can be up to 2 GB, GemFS takes disks up to 128 GiB and grows into free room on its disk at start. A GemOS 0.3 disk updates from a USB stick and keeps its files; app packages built for 0.3 no longer start (programs moved to a new address).

### Run in QEMU

| Host | Download | Start after extracting |
| --- | --- | --- |
| Apple Silicon Mac | `GemOS-Apple-Silicon-*.zip` | Double-click `RunGemOS.command` |
| Windows x64 | `GemOS-Windows-x64-*.zip` | Double-click `RunGemOS.bat` |
| Linux | `GemOS-Linux-*.zip` | Run `./RunGemOS.sh` |

The ZIPs contain the launcher and its embedded disk images. The Mac launcher uses Homebrew to install QEMU when needed. Windows uses WinGet when available. On Linux, install your distribution's desktop QEMU package first.

The launchers keep the system disk, `gemos.img`, in the host's application data directory, with GemOS and your files. Every start puts this release's update floppy in drive A: with an older disk, open **Apps → Version Manager**, choose **Update** and restart. Launchers before 0.3.0 kept files in `data.img`, which 0.3.0 does not read. Use **GemOS → Shutdown** to finish a session.

### Install CD

`GemOS-*.iso` is the install CD. A legacy BIOS starts it as a floppy (El Torito floppy emulation, like a Windows 98 CD), and GemOS Setup installs GemOS on an empty IDE disk from it; the CD drive then opens, and the next start comes from the disk. In a VM: attach an empty disk as the first IDE disk and the ISO as a CD-ROM, boot with the disk first (`-boot order=cd`). On a real PC, burn it as a disc image to a CD-R; Setup erases the whole disk it installs to. Later, a newer release's CD updates GemOS through Version Manager (it reads `GEMOS.GPK` on the CD). `GemOS-*-install.img` is the same installer on a floppy, `GemOS-*-update.img` the update floppy. To update an installed GemOS from a USB stick, copy `GemOS-*.gpk` to a stick formatted as FAT (on a Mac: Disk Utility, MS-DOS (FAT), Master Boot Record), plug it in and open **Apps → Version Manager**. `SHA256SUMS.txt` lists the hashes of all downloads.
