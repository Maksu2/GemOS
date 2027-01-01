# GemOS 1.0.0-rc1

This describes the test candidate of 1.0 (December 2026); menu names are those of that version. Results from QEMU do not replace trials on physical hardware, above all on the Toshiba Satellite 2060CDS.

## Configuration

GemOS is compiled for i586. QEMU profiles with the CPU model `pentium` approximate a K6-2. The desktop needs a linear VBE framebuffer. The 800×600 profile uses 32 bpp with 2 MiB of VRAM, and 16 bpp with 1 MiB. Files go to ATA/GemFS. USB supports FAT mass storage at full speed through OHCI or UHCI, also through the supported hubs. [USB and BIOS limits](HARDWARE-091.md)

A cold start of the ISO needs El Torito without emulation and extended CD reads from the BIOS, and an ATAPI drive for the installer. For a fresh installation use a separate empty disk. Keep the disk with Windows 98 apart. [Installation](INSTALL.md)

## Updating and recovery

1. Shut GemOS down and make a full image of its disk on another medium. Keep a copy of the files of `/Home` as well. The disk image covers the MBR, Stage 1/2, the kernel and all of GemFS with the installed programs. Before updating, check the size, SHA-256 and readability of the copy. In QEMU, a copy of the image made with the machine off is enough.
2. Check the SHA-256 of the GPK and copy it to the root folder of a FAT32 USB stick. Start from the hard disk with USB unplugged. Plug the stick in only on the desktop. In **Apps → Version Manager** choose **Check drives**, then **GemOS 1.0.0-rc1 → Update**.
3. Wait until the write is confirmed. Take the stick out, restart from the hard disk and check the version, a document of your own and Rich Text.
4. To go back, shut the system down and keep documents made after the update separately. Restore the verified full copy to the same GemOS disk, or start the copy from before the update in QEMU. Version Manager marks an older package as **Older**. The kernel area has one copy, so an interrupted write may need the image restored offline.

The GPK holds only the kernel. The running system does the update, and it has to be able to read the stick already. Up to 1.1.0 a package keeps the MBR and the stages of the boot loader. Since 1.1.1 the new kernel also brings its loader and switches the disk to it, with the partition table kept ([how](PACKAGES.md#the-loader)). The installed Rich Text and its fonts stay on GemFS.

## Behaviour while working

The desktop hands reading programs, saving the start-up log and resetting the wallpaper to a bounded disk queue. The ATA and ATAPI drivers give up the CPU during long waits for the hardware and keep the IDE channel to themselves. GemFS operations are still serialized. A window that waits for data from the disk may show an earlier state while other windows take events.

Copying and importing in Files run in the background. **Esc** asks for the operation to be rolled back. During a rollback Files does not start another operation on the same view. Closing Files also asks for its running task to be rolled back. If the write finished before the cancellation was handled, Files reports a successful paste. With a damaged medium or a loss of power the limits of GemFS still apply. [Format and recovery](GEMFS.md)

Rendering splits an area into bands of at most 32 physical rows. Between portions the loop can handle input and drop the remaining bands when a new full redraw replaces them. Rendering still keeps one buffer in RAM. The longest band is an observation, not a guaranteed time. It depends, among other things, on rasterizing glyphs and writing to VRAM.

## The trial on the Toshiba

- Write down the BIOS version, the GemOS version, the way it was started and the model of the USB stick. Try starting from the hard disk without USB. On the desktop, check the import of a small file and opening the copy from GemFS again.
- A known symptom in versions up to 1.1.0: the start stops in Stage 2 when a stick is plugged in from power-on. The way around it is to plug it in on the desktop, and [the fix is in 1.1.1](HARDWARE-091.md#starting-with-a-usb-stick-plugged-in). In a separate, read-only trial compare a start without USB with a start with the same stick, without running Setup or Update. Film the screen from power-on, or photograph the last visible message. Write down whether the screen goes dark, changes its mode or already shows the kernel log. The last line may be, for example, `GemOS Stage 2`, `A20 enabled`, `Memory map OK` or `Kernel loaded`. The words Stage 2 alone do not show the cause.
- With a backup made, check an update with USB unplugged during the start, opening an old RTF and text again, copying, and cancelling in Files. Shut down and start again. Write down the VBE mode and any problems. Check a fresh ISO only on a separate empty disk and a computer with a working CD drive.
