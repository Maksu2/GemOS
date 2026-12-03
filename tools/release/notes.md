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

`GemOS-*.iso` is the install CD. It requires BIOS support for El Torito no-emulation boot and extended CD reads. GemOS Setup installs on an empty IDE disk, ejects the CD, and restarts from the disk. In a VM, attach an empty IDE disk and the ISO as an IDE CD-ROM, with the hard disk first in the boot order (`-boot order=cd`). On a real PC, burn the ISO as a disc image to a CD-R. Setup erases the selected disk. Version Manager can also read `GEMOS.GPK` from the CD on an existing installation. `GemOS-*-install.img` is the floppy installer and `GemOS-*-update.img` is the update floppy. To update from USB, copy `GemOS-*.gpk` to a FAT-formatted stick, plug it in after the desktop starts and open **Apps → Version Manager**. `SHA256SUMS.txt` lists the hashes of all downloads.
