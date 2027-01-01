# GemOS 2.0.0

The whole system has a new look, and it speaks Polish and English.

- **Desktop.** A dock with colourful signs, a Start you just type into, soft windows with shadows, and the clock straight on the background.
- **Settings.** Six colours, light and dark, a wallpaper, date and time, Polish or English. A change shows at once in every program and stays after a restart.
- **Programs.** Files, Editor, Terminal, Paint, Photos, Rich Text, Tasks, Versions, the Log and the installer are drawn anew. Files filters its list as you type. The Editor has ordinary, comfortable letters.
- **Shared parts.** The same Open and Save as windows in every program, and one clipboard for all of them.
- **More reliable starts** (the fixes of 1.1.1, which had no release of its own). The loader no longer waits forever for the keyboard controller: the Toshiba now starts with a USB stick plugged in. Updates bring their own loader.
- **What stays:** your files, the disk format and the programs of 1.1. Rich Text from 1.1 keeps working, but gets the new look only when you update its package.
- **What is gone:** typing a colour code in Paint (there are twelve colours, and the right button picks one from the picture), the list of PCI devices, and the state of a process in Tasks.

Tested in QEMU, and running on a Toshiba Satellite 2060CDS (K6-2). GemOS starts in Polish; for English open **Ustawienia → Język**.

| To… | Download | Then |
| --- | --- | --- |
| Update GemOS on a real PC | `GemOS-v2.0.0-usb-update.zip` | Back up the disk. Extract both `.gpk` files onto a FAT32 USB stick. Plug it in only once the desktop is up, open **Versions**, and choose **Update** for GemOS, then for Rich Text. **Take the stick out** and restart. |
| Install from scratch | `GemOS-v2.0.0.iso` | Start from the CD, or attach the ISO in an emulator. **The installer erases the chosen disk.** |
| Try it on Windows x64 | `GemOS-Windows-x64-v2.0.0.zip` | Extract and run `RunGemOS.bat`. The launcher keeps the disk and your files between runs. |
| Try it on an Apple Silicon Mac | `GemOS-Apple-Silicon-v2.0.0.zip` | Extract and double-click `RunGemOS.command`. |
| Try it on Linux | `GemOS-Linux-v2.0.0.zip` | Extract and run `./RunGemOS.sh`. |

Floppy images are there too, and `SHA256SUMS.txt` has the checksums.

More: [installation](https://github.com/Maksu2/GemOS/blob/v2.0.0/docs/INSTALL.md), [updates and the loader](https://github.com/Maksu2/GemOS/blob/v2.0.0/docs/PACKAGES.md), [the interface](https://github.com/Maksu2/GemOS/blob/v2.0.0/docs/INTERFACE.md).
