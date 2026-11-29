GemOS is a 32-bit x86 desktop OS. This test release includes the graphite desktop, a labelled dock, Files, a file manager written in Rust that runs as a user program (it creates folders and text files, renames, copies, pastes and deletes entries on GemFS), and a text editor with mouse and keyboard selection, cut, copy and paste, undo and redo, find, and files up to 128 KB. Windows resize from any edge or corner, and the maximize button works in Files, the Terminal and the editor, which wraps its text to the window's width. Clicks, opening and closing windows redraw only what changed, which keeps the desktop responsive under QEMU's software emulation. New in 0.3.0: GemOS starts from one system disk (boot area and GemFS), and **Apps → Version Manager**, written in Rust, shows the installed version and apps and installs GemOS updates and apps from a FAT12 floppy in drive A. The install floppy starts **GemOS Setup**, which installs GemOS on an empty disk.

### Run in QEMU

| Host | Download | Start after extracting |
| --- | --- | --- |
| Apple Silicon Mac | `GemOS-Apple-Silicon-*.zip` | Double-click `RunGemOS.command` |
| Windows x64 | `GemOS-Windows-x64-*.zip` | Double-click `RunGemOS.bat` |
| Linux | `GemOS-Linux-*.zip` | Run `./RunGemOS.sh` |

The ZIPs contain the launcher and its embedded disk images. The Mac launcher uses Homebrew to install QEMU when needed. Windows uses WinGet when available. On Linux, install your distribution's desktop QEMU package first.

The launchers keep the system disk, `gemos.img`, in the host's application data directory, with GemOS and your files. Every start puts this release's update floppy in drive A: with an older disk, open **Apps → Version Manager**, choose **Update** and restart. Launchers before 0.3.0 kept files in `data.img`, which 0.3.0 does not read. Use **GemOS → Shutdown** to finish a session.

### Bootable ISO

Attach `GemOS-*.iso` as a CD-ROM in an x86 VM with a legacy BIOS and boot from the CD. For writable storage, attach a GemFS image as a separate IDE disk. `GemOS-*-update.img` is the update floppy on its own. To install GemOS on an empty disk, start from `GemOS-*-install.img` with the disk attached as the first IDE disk (`-boot order=ca`), follow GemOS Setup, take the floppy out and restart. `SHA256SUMS.txt` lists the hashes of all downloads.
