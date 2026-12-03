GemOS install CD
================

Start the computer from this CD. The BIOS needs El Torito no-emulation
boot and extended INT 13h CD reads. GemOS Setup opens by itself. Nothing on the
hard disk changes until you choose a disk in Setup and confirm
"Erase and install".

Installing erases the WHOLE disk you choose, with any other system on it.
To keep it, put a spare disk in the computer first (an old IDE disk, or a
CompactFlash card in an IDE adapter).

After the install the CD drive opens. Take the CD out and restart: GemOS
starts from the disk. If the computer starts this CD again, set the hard
disk first in the BIOS boot order.

Updates: put a newer GemOS CD in and open Apps -> Version Manager. It
reads GEMOS.GPK from the CD (and packages from a floppy in drive A) and
installs the newer kernel; it runs after a restart. Your files stay.

On this CD:
  BOOTCD.BIN   no-emulation BIOS loader and the kernel
  INSTALL.IMG  HDD boot area used by Setup
  GEMOS.GPK    the GemOS system package, for Version Manager
  LICENSE.TXT  GemOS licence (MIT)
  OFL.TXT      licence of the Inter font (SIL Open Font License)

More: docs/INSTALL.md in the GemOS repository.
