# GemOS 0.9.1: wider hardware

## USB

Files and Versions share one USB reader. It supports PCI OHCI and UHCI
controllers and full-speed (12 Mbit/s) mass storage with the Bulk-Only
protocol, SCSI commands and 512 B sectors. FAT12/16/32 is read only. GemOS
checks the first controller of each kind on PCI buses 0–7 and takes the first
readable storage. Opening the source again in Files, or checking the drives
again in Versions, repeats the detection.

Hubs that report themselves as full-speed devices work, up to two in one
chain and up to eight ports each. USB 2.0 hubs may work if they connect in the
USB 1.1 compatible mode. The driver skips low-speed devices, high-speed ports
and ports that report overcurrent. Keyboards, mice, UAS, EHCI, xHCI and
writing over USB are not supported. The disk uses LUN 0 and the commands READ
CAPACITY(10)/READ(10).

The kernel takes the USB controller from the BIOS before it talks to the PS/2
keyboard and mouse: until then, a BIOS that emulates them over USB stands
between the kernel and ports 60h and 64h.

One search has a budget of 15 s and up to 16 addressing attempts per
controller. A control transfer has up to 1 s, a single bulk transfer up to
3.5 s, and the reset of a hub port is polled for up to 300 ms. When the stick
is pulled out, reading stops. GemFS rolls a failed import back. After plugging
the stick in again, choose the USB source again.

## The install CD

`make install-cd` builds an independent ISO 9660 image with El Torito without
emulation. The BIOS loads the first block of the CD, and the CD program then
uses INT 13h AH=42h extensions with 2048 B blocks. The installer writes to the
hard disk a separate area, `INSTALL.IMG`, with Stage 1 and Stage 2 for the
disk. The ISO carries a kernel up to the limit of the disk's boot area
(4,161,024 bytes), while the legacy floppy and the GPK have their own limits.
`make install-cd` does not depend on making floppies.

The BIOS has to start no-emulation CDs and offer extended CD reads. Firmware
that only emulates floppies needs an older CD or the floppy version. The
installer reads the CD from an ATAPI drive and installs the system on the
chosen ATA disk. SeaBIOS was tested in QEMU. The BIOS of the physical Toshiba
has not been verified with this ISO.

## Starting with a USB stick plugged in

A Toshiba Satellite 2060CDS with GemOS up to 1.1.0 stops in Stage 2 when a
stick is in the port from power-on. The main suspect: Stage 2 switched on the
A20 line through the keyboard controller and waited for it forever, and a BIOS
busy with USB may not answer. In QEMU without that controller
(`-machine pc,i8042=off`) the loader of 1.1.0 stops in Stage 2 too, right after
the first line.

Since 1.1.1 Stage 2 first checks whether A20 already works, then asks the BIOS,
and leaves the keyboard controller and port 92h for last, with a time limit.
The new loader comes with the update and works from the **second** restart
([PACKAGES.md](PACKAGES.md#the-loader)). Until the first restart, keep the
stick out. On the real Toshiba, GemOS 2.0 starts with the stick in the port
(1 January 2027). If another computer stops, the last line on the screen names
the step that did not finish.

## Verification

`tools/test_usb_files.py` takes `--usb-controller ohci|uhci`,
`--usb-hubs 0|1|2` and `--disconnect`. The test goes in through Files, imports
files and folders from FAT32, and checks their content and the handling of a
pulled stick. `tools/test_hardware_upgrade.py --upgrade-from IMAGE` takes the
system disk of an older GemOS and the `RICHTEXT.GPK` of that version next to
it, adds Rich Text, an RTF document and a text file, updates through Versions,
then starts twice (old and new loader), opens the document from Files and
compares the data. `tools/test_loader.py` checks the loader itself.

The full CD test is `tools/smoke.py --install --boot cdrom --image
build/gemos.iso`. A trial above the floppy's limit ran on a separate build with
768 KiB of extra data in the read-only section: a kernel of 1,618,020 B started
from the CD, was installed on an empty disk and started from the hard disk. The
trial data is only in that test build.
