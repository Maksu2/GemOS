#!/usr/bin/env python3
"""GemOS QEMU smoke test.

Boots a copy of build/gemos.img headless (the system disk: boot area and
a fresh GemFS partition, 128 MB, serial log to a file, HMP monitor on a
unix socket) and drives the desktop through the monitor:

  * the kernel reaches "[BOOT] Window Manager Active",
  * the desktop screendump is a rendered 1920x1080 frame,
  * a mouse move over the empty desktop draws only the cursor again: no
    full frame (the kernel logs how many frames of each kind it drew),
    and no trace of the arrow on the wallpaper; typing into UTERM.ELF
    draws only partial frames, which leave the screen exactly as a full
    frame draws it,
  * the clock in the topbar shows a new minute by itself (QEMU's clock
    starts a few seconds before one), and the Log Viewer new log lines,
  * UTERM.ELF, ABOUT.ELF and UTEXTEDIT.ELF are started from the topbar menus,
    open their console window, close on Esc and are reaped with exit=0,
  * windows open between the topbar and the dock, a second one moves off
    the first one's corner, and a dragged window keeps its title bar there,
  * every character of a hosted console sits in its own cell of the grid,
  * the File Explorer starts ABOUT.ELF and USRSMOKE.ELF from GemFS, and a
    click on an entry leaves no drag outline behind,
  * every frame checked must appear on screen by itself: no input is sent
    while waiting for it,
  * the serial log has no PANIC, user fault, allocation failure or refused
    disk write, and no line was printed into the middle of another one;
    on a GemFS disk the kernel found nothing to reclaim at mount,
  * Start -> Shut down turns the machine off (QEMU exits by itself) after
    the kernel has stopped GemFS; every mode but --selftest ends this way,
  * after QEMU has stopped, tools/mkgemfs check finds GemFS on the disk
    consistent.

GemFS on the system disk is fresh, or with --data-disk "unsigned" (its
partition holds random bytes) or "damaged" (a GemFS superblock with a
wrong checksum); --no-data-disk takes the partition out of the partition
table. With --boot cdrom the image is an ISO and the data disk a separate
GemFS disk (tools/mkgemfs format). --preboot boots once on the new disks and shuts down
before the test, which then runs on a second boot. --leftovers then adds
files that must survive and what a crash in the middle of writes and
deletes can leave: blocks and inodes that nothing uses. A boot during which
the blocks of one file cannot be mapped must free none of them and write
nothing; the test runs on the next boot, which must free exactly them,
after which tools/mkgemfs check finds nothing wrong. --slow-writes N lets
QEMU write only N requests per second to the data disk. --expect-unchanged
data|boot compares the SHA-256 of the disk image ("data") or of its boot
area in front of the partition ("boot") before and after the test: the
kernel must not have written a single byte there. Use "files" to compare
all GemFS directory entries and contents except the boot log.

--install boots --image as the install floppy (make all: build/install.img)
next to an empty 64 MB disk: GemOS runs in setup mode, GemOS Setup
installs it on the disk (Enter, Enter), restarts, and the next start comes
from the disk, with GemFS in its partition. With --boot cdrom --image is
the install CD (build/gemos.iso) in the CD drive of the secondary channel:
the BIOS starts in El Torito no-emulation (or legacy floppy emulation),
Setup reads the HDD boot area from the CD
and opens the drive after the install, and on the next start (the CD back
in) Version Manager reads GEMOS.GPK from it.

--packages tests Version Manager (docs/PACKAGES.md): a USB stick on an
OHCI controller (tools/mkstick: FAT32 in an MBR partition, with the "._"
files a Mac leaves) with a system package (this kernel with another
version in its header), a CD (tools/mkiso) with an app, and a FAT12 floppy
with a damaged package. Version Manager lists them, installs the first two
with Enter and refuses the third; the app starts from the Apps menu, empty
drives are reported, and after a restart the new kernel runs and the app
is still in the menu.

With --matrix it runs the smoke test once per machine variant (32/64/256 MB
of RAM, no GemFS partition, 4 MB of VRAM, a partition without GemFS or with a damaged superblock, a second boot, a slow
disk, a machine without ACPI, which Shutdown cannot turn off: the kernel
halts and says so on the screen, and a disk after a crash); each variant
also checks log lines that show which path the kernel took.

With --selftest it boots the self-test image (make selftest) instead, with
a second disk without GemFS: kernel/selftest.c checks the heap, the pool,
the ELF loader, GemFS and the file syscalls (also long ones, on a disk it
slows down), the FPU state and every exception a Ring 3 program can raise,
logs "[SELFTEST] RESULT", then
overflows its kernel stack on purpose; the log must end in the double
fault panic that names the overflow. The self-test boots twice on the same
disks: between the boots the harness checks the GemFS disk and the files
the first boot wrote, and the second boot checks those files again and
finds nothing to reclaim at mount. The
second disk must come out of both boots unchanged.

With --editor it tests UTEXTEDIT.ELF with files instead: Esc and the close
button ask before unsaved text is lost (a box lined up with the console
grid appears over the text, Esc cancels it), Y saves under a new name, the
File Explorer opens that file in the editor, which saves it again, N
discards, and saving over UTERM.ELF shows an error; the file is then read
on the host. It also pages and drags the Explorer scrollbar through a
110-entry directory, then opens the last file.

With --stress N it runs a load test instead: N cycles of opening all
three programs from the menus, typing into them and moving the mouse while
they start and exit, then closing them (Esc or the close button, taking
turns). Every process must be reaped with exit=0, the log must stay free of
failures and interleaved lines, and the desktop must be empty at the end.

Artifacts (serial log, QEMU output, PNG screenshots) go to --out.
Only the Python standard library is used.

Exit status: 0 = PASS, 1 = FAIL, 2 = setup error.
"""

import argparse
import hashlib
import importlib.machinery
import os
import random
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import types
import zlib

# The desktop runs at 1920x1080 with ui_scale 2.0 (kernel/kernel.c), so
# PS/2 mouse deltas and all coordinates below are logical (960x540) pixels.
# Smaller modes use ui_scale 1.0; --resolution changes both.
UI_SCALE = 2
SCREEN_SIZE = (1920, 1080)

# What the tests look for on the screen (kernel/ui/palette.c: emerald, light)
PAPER_RGB = (0xFF, 0xFF, 0xFF)
DOCK_HEIGHT = 62
CLIENT_TOP = 41  # below the bar of a window (40 and the edge)
# 2 is GemOS 2.0. An update starts on an older system: 1 is 1.0 to 1.1,
# with Start in the corner, 0 has menus on top.
DESIGN = 2


def set_resolution(width, height):
    global UI_SCALE, SCREEN_SIZE
    SCREEN_SIZE = (width, height)
    UI_SCALE = 2 if width >= 1920 and height >= 1080 else 1


# Machine variants for --matrix: name, extra arguments, log lines that
# must appear (regular expressions).
MATRIX = [
    ("disk-128M", ["--expect-unchanged", "boot"],
     [r"\[GFX\] BGA page flipping enabled",
      r"\[BOOT\] Boot drive 0x00000080",
      r"\[GemFS\] Mounted GemFS v4 on [^\n]*\(partition from sector 8192\)",
      r"\[PROC\] Programs on GemFS: 4 seeded, 0 up to date"]),
    ("32M", ["--memory", "32"], [r"\[MEM\] Heap 0x"]),
    # the CPU class of the Toshiba GemOS is meant for: no CMOV, no FXSR
    ("pentium", ["--cpu", "pentium"],
     [r"\[FPU\] Per-task state with FNSAVE"]),
    ("64M", ["--memory", "64"], [r"\[MEM\] Heap 0x"]),
    # the kernel maps all the RAM and programs get it: no "not used above"
    ("256M", ["--memory", "256"],
     [r"\[PAGING\] Kernel map of RAM: 0-0x10000000"]),
    ("no-data-disk", ["--no-data-disk", "--expect-unchanged", "data"],
     [r"\[GemFS\] [^\n]*: no GemFS partition, not mounted",
      r"\[GemFS\] No GemFS disk", r"No file system: programs run"]),
    # 2 MB of VRAM, as on the Toshiba: 800x600 in 32 bits
    ("vga-2M", ["--vga-mem", "2", "--resolution", "800x600"],
     [r"Resolution: 800x600x32"]),
    # 1 MB: 800x600 only fits in 16 bits (r5g6b5), converted on the way out
    ("vga-1M", ["--vga-mem", "1", "--resolution", "800x600", "--bpp", "16"],
     [r"Resolution: 800x600x16"]),
    ("vga-4M", ["--vga-mem", "4", "--resolution", "1280x800"],
     [r"Resolution: 1280x800x32", r"page flip unavailable, using memcpy"]),
    ("unsigned-disk", ["--data-disk", "unsigned", "--expect-unchanged", "data"],
     [r"\[GemFS\] [^\n]*: no GemFS signature, not mounted",
      r"\[GemFS\] No GemFS disk"]),
    ("damaged-superblock",
     ["--data-disk", "damaged", "--expect-unchanged", "data"],
     [r"\[GemFS\] [^\n]*: superblock checksum mismatch, not mounted",
      r"\[GemFS\] No GemFS disk"]),
    ("second-boot", ["--preboot", "--expect-unchanged", "files"],
     [r"\[GemFS\] Mounted GemFS v4",
      r"\[PROC\] Programs on GemFS: 0 seeded, 4 up to date"]),
    # every write takes about 80 ms, as on a busy host (CI once took longer
    # than the old ATA timeout to flush a new disk image)
    ("slow-disk", ["--slow-writes", "12"],
     [r"\[GemFS\] Mounted GemFS v4",
      r"\[PROC\] Programs on GemFS: 4 seeded, 0 up to date"]),
    # Without ACPI, exercise the APM fallback.
    ("no-acpi", ["--no-acpi"], [r"\[GemFS\] Mounted GemFS v4"]),
    # a crash left blocks and inodes that nothing uses: a boot that cannot
    # read the whole tree leaves them, the next one frees them
    ("after-crash", ["--preboot", "--leftovers"],
     [r"\[PROC\] Programs on GemFS: 0 seeded, 4 up to date"]),
    # a disk with room after GemFS (installed by an older GemOS, or moved
    # to a bigger disk): the file system grows into it at mount, past what
    # its first bitmap covers (128 MB), then again past 4 GB (more than
    # GemFS v3 could be), with its extra bitmap moved to the new room
    ("grow", ["--disk-size", "300"],
     [r"\[GemFS\] Grew from 12 MB to 296 MB"]),
    ("grow-twice", ["--preboot", "--disk-size", "300,6000"],
     [r"\[GemFS\] Mounted GemFS v4 [^\n]*: 303104 KB",
      r"\[GemFS\] Grew from 296 MB to 5996 MB"]),
]

# Topbar menus (kernel/gui/topbar/topbar.c): "GemOS" at x 10..80, "Apps" at
# x 90..160, bar height 28. Menus open at y=28 with 24 px items
# (kernel/ui/menu.h), so item i is centred at y = 29 + 24*i + 12.
MENU_GEMOS = (40, 13)
MENU_APPS = (121, 13)


def menu_item(x, index):
    return (x, 41 + 24 * index)


# What to type into Start
PROGRAMS = {"Terminal": "terminal", "Editor": "edytor", "Files": "pliki", "Log": "dziennik",
            "Versions": "wersje", "Settings": "ustawienia", "Tasks": "zadania", "Paint": "paint",
            "Photos": "zdj", "Rich Text": "rich", "Shut down": "wylacz"}


class Window:
    """A window as the kernel logs it: "[WM] Placed x= y= w= h=" for every
    window, "[CONSOLE] Opened PID= handle= x= y= w= h=" for a hosted app
    (kernel/gui/wm/wm.c places windows between the topbar and the dock)."""

    GEOMETRY = r"x=(\d+) y=(\d+) w=(\d+) h=(\d+)"

    def __init__(self, x, y, w, h):
        self.x, self.y, self.w, self.h = x, y, w, h

    @classmethod
    def parse(cls, match):
        return cls(*(int(v) for v in match.groups()[-4:]))

    def inside(self, area):
        return (self.x >= area.x and self.y >= area.y and
                self.x + self.w <= area.x + area.w and
                self.y + self.h <= area.y + area.h)

    def __str__(self):
        return "%dx%d at (%d,%d)" % (self.w, self.h, self.x, self.y)

    # Points on the window (kernel/gui/wm/wm.c: 1 px edge, a 40 px bar,
    # buttons of 26 px, 27 apart)
    def title_bar(self):
        """On the bar, where no program has a button."""
        return (self.x + self.w - 104, self.y + 4)

    def close_button(self):
        return (self.x + self.w - 23, self.y + 20)

    def maximize_button(self):
        return (self.x + self.w - 50, self.y + 20)

    def minimize_button(self):
        return (self.x + self.w - 77, self.y + 20)

    # Edges and corners that resize the window: the 3 px of the frame along
    # each edge and 4 px outside it (kernel/gui/wm/wm.c)
    def bottom_right(self):
        return (self.x + self.w - 2, self.y + self.h - 2)

    def left_edge(self):
        return (self.x + 1, self.y + self.h // 2)

    def right_edge(self):
        return (self.x + self.w - 2, self.y + self.h // 2)

    def top_edge(self):
        return (self.x + self.w // 2, self.y + 1)

    def client(self):
        return (self.x + 4, self.y + CLIENT_TOP + 1, self.x + self.w - 4,
                self.y + self.h - 4)

    def console_cell(self, row, col):
        """The middle of a console's cell (kernel/console.c: 8x18 cells
        after 8 px of padding)."""
        x, y = self.x + 9 + 8 * col, self.y + CLIENT_TOP + 8 + 18 * row
        return (x + 2, y + 2, x + 6, y + 14)

    def inked_cells(self, image, row, cols):
        """The columns of a console row whose cell differs from the background."""
        ground = image.logical_rgb((self.x + 5, self.y + CLIENT_TOP + 4))
        return [col for col in cols
                if not all_color(image.logical_area(self.console_cell(row, col)), ground)]


# The mouse moved over the empty desktop (logical points between the
# topbar and the dock): only the cursor may be drawn again.
CURSOR_PATH = [(480, 270), (800, 150), (150, 400), (600, 450), (300, 100),
               (700, 300)]
CURSOR_SIZE = (12, 17)  # the arrow (kernel/ui/cursor.c)
# "[GFX] Frames: full= partial= cursor=" (kernel/kernel.c), at most every
# 2 s
FRAMES_RE = re.compile(
    r"\[GFX\] Frames: full=(\d+) partial=(\d+) cursor=(\d+)")
FRAMES_LOG_DELAY = 2.5
# QEMU's clock starts this many seconds before a new minute, so the clock
# in the topbar (x from 80 px left of the right edge) changes then
CLOCK_FLIP = 14

# Stress test.
# Mouse path over the windows, the desktop and the dock (no clicks).
STRESS_WIGGLE = [(300, 200), (700, 300), (500, 480), (880, 520), (200, 400),
                 (640, 140), (60, 300)]


# kernel/ui/textcon.c: the background of the panic screen
PANIC_RGB = (0x8B, 0x2E, 0x1F)

# --install: the empty disk GemOS Setup installs to
INSTALL_DISK_SIZE = 64 * 1024 * 1024

# --packages: Version Manager and the apps the packages put in the menu
VERSIONS_MENU = ((121, 13), (130, 41 + 24 * 4))  # GemOS 0.3: Apps -> Version Manager
TEST_SYSTEM_VERSION = "9.9.9-smoke"
MKGPK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkgpk")
MKFLOPPY = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkfloppy")
MKISO = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkiso")
MKSTICK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkstick")
ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CD_DRIVE = "file=%s,if=ide,index=2,media=cdrom,format=raw"  # secondary master


def explorer_entry(window, row):
    """Inside a visible row of Files (userland/explorer/view.rs)."""
    return (window.x + 250, window.y + 61 + 32 * row)


def explorer_rows(window):
    return (window.h - 2 - 44 - 6) // 32


EXPLORER_HOME = "/Home"
EXPLORER_USRSMOKE = 1  # /Home was created before the built-in programs.
EXPLORER_ABOUT = 3
EDITOR_NOTE_ROW = 1  # The home folder contains Projects and the saved file.
EXPLORER_DIR = EXPLORER_HOME + "/Projects"
EXPLORER_ITEMS = 110
EXPLORER_LAST_FILE = EXPLORER_DIR + "/NOTE-110.TXT"
RENAME_FOLDER = "My Work"
RENAME_DIR = EXPLORER_HOME + "/" + RENAME_FOLDER
RENAME_FILE = RENAME_DIR + "/final notes.txt"
NEW_TEXT_FILE = EXPLORER_HOME + "/Nowy tekst.txt"
RENAME_FILES = {"draft.txt": b"The original draft.\n",
                "taken.txt": b"Keep this other file.\n"}
EDITOR_FILE = EXPLORER_HOME + "/notes.txt"
EDITOR_SAVED = b"first line +more\nsecond"
# editing with the keyboard and the mouse (editor_features)
EDITOR_FEATURES_FILE = EXPLORER_HOME + "/features.txt"
EDITOR_FEATURES_SAVED = (b"alpha BETA gamma\n2nd line\nalpha  gamma\n"
                         b"second line")
# a file over the old 8 KB limit, opened, extended and saved again
EDITOR_BIG_FILE = "/big.txt"
EDITOR_BIG_TEXT = b"".join(b"line %05d of a file that the editor once could not open\n" % i
                           for i in range(1, 1601))
# QEMU sendkey names of the characters the test types
SENDKEY = {" ": "spc", "\n": "ret", ".": "dot", "/": "slash",
           "+": "shift-equal", "-": "minus", "?": "shift-slash"}


POLISH_KEYS = dict(zip("ąćęłńóśźż", "acelnosxz"))


def key_names(text):
    keys = []
    for ch in text:
        if ch.lower() in POLISH_KEYS:
            keys.append(("shift-" if ch.isupper() else "") + "alt_r-" + POLISH_KEYS[ch.lower()])
        else:
            keys.append(SENDKEY.get(ch) or ("shift-" + ch.lower() if ch.isupper() else ch))
    return keys



def pixels_changed(before, after):
    return sum(1 for i in range(0, len(before), 3)
               if before[i:i + 3] != after[i:i + 3])


def spans(cols):
    """Columns as ranges: [6, 7, 8, 77] -> "6-8, 77"."""
    parts = []
    for col in cols:
        if parts and parts[-1][1] == col - 1:
            parts[-1][1] = col
        else:
            parts.append([col, col])
    return ", ".join(str(a) if a == b else "%d-%d" % (a, b)
                     for a, b in parts) or "none"


def reddish_pixels(area):
    """Pixels of the error style (CONSOLE_ERROR_COLOR, a light red)."""
    return sum(1 for i in range(0, len(area), 3)
               if area[i] > 100 and area[i] > area[i + 1] + 50 and
               area[i] > area[i + 2] + 50)

# How long a frame may take to show up on its own (seconds). The first
# window of a font size is the slowest: its glyphs are rasterized on the
# first render (about 1 s under TCG).
DESKTOP_TIMEOUT = 20.0
WINDOW_TIMEOUT = 10.0

# The self-test: time for all of its checks, then for the deliberate
# kernel stack overflow to reach the double fault handler.
SELFTEST_TIMEOUT = 120.0
SELFTEST_PANIC_TIMEOUT = 30.0
SELFTEST_OVERFLOW = "[SELFTEST] Overflowing the kernel stack on purpose"
SELFTEST_DOUBLE_FAULT = re.compile(
    r"\[PANIC\] CPU Exception 8: Double Fault - kernel stack overflow "
    r"\(guard page\)\n(?:  .*\n)*System Halted\.")

FAILURE_PATTERNS = [
    r"PANIC",
    r"\[USERFAULT\]",
    r"Faulted PID",
    r"allocation failed",
    r"Alloc failed",
    r"Failed to",
    r"\[ELF\]",
    r"\[ATA\] (Refused|[a-z ]+ failed)",
    r"\[GemFS\] (Nothing reclaimed|Reclaiming stopped)",
]

# Kernel log lines start with a "[Tag] " prefix; indented lines continue the
# previous one. A tag after other text means that one line was printed into
# the middle of another.
LOG_TAG = re.compile(r"\[[A-Za-z][A-Za-z0-9_]*\] ")


class SmokeError(Exception):
    pass


MKGEMFS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkgemfs")
DATA_DISK_SIZE = 10 * 1024 * 1024
SPARE_DISK_SIZE = 1024 * 1024

# Files the self-test writes on its first boot and checks on the second:
# PERSIST_TEXT in kernel/selftest.c, the FILETEST table in
# include/gemos/selftest_abi.h.
PERSIST_NOTE = "/persist/a/b/note.txt"
PERSIST_TEXT = b"Written by the GemOS self-test; the next boot reads it.\n"
FILETEST_BIG = "/fstest/big.bin"
FILETEST_TABLE = bytes((((i >> 8) ^ (i * 13 + 5)) & 0xFF)
                       for i in range(81920))

# --leftovers: files that must come out of the test as they went in, the
# second one with an indirect block (15 blocks of 4 KB), the third with the
# double-indirect block (1100 blocks), and what a crash left besides them
# (see add_leftovers).
KEPT_SMALL = "/kept/small.txt"
KEPT_BIG = "/kept/big.bin"
KEPT_HUGE = "/kept/huge.bin"
LEFTOVERS_RECLAIMED = ("[GemFS] Reclaimed 1064 blocks and 5 inodes that no "
                       "file or directory used")


def mkgemfs(*args):
    return subprocess.run([sys.executable, MKGEMFS] + list(args),
                          capture_output=True)


def gemfs_content(path):
    """File and directory content, independent of the replaceable boot log."""
    module = load_mkgemfs()
    fs = module.GemFS(path)
    try:
        entries = []
        pending = [(fs.resolve("/"), "")]
        while pending:
            directory, parent = pending.pop()
            for _, _, number, kind, name in fs.entries(directory):
                filename = f"{parent}/{name}"
                inode = fs.read_inode(number)
                if filename == "/Boot log.txt" and kind == module.TYPE_FILE and inode.flags & 1:
                    continue
                if kind == module.TYPE_DIR:
                    pending.append((number, filename))
                    content = None
                else:
                    content = hashlib.sha256(fs.read_data(inode)).hexdigest()
                entries.append((filename, kind, inode.flags, inode.version, content))
        return sorted(entries)
    finally:
        fs.close()


def random_bytes(size, seed):
    """The same bytes on every run, so a failure can be repeated."""
    return random.Random(seed).randbytes(size)


# --upgrade-from: files on the old system's disk that the update must
# keep, all of a size a GemFS v3 disk holds (the photo: 768 blocks)
def upgrade_files():
    return {"/Home/kept/small.txt": b"Written before the update.\n",
            "/Home/kept/big.bin": random_bytes(60 * 1024, 0x4B45),
            "/Home/kept/photo.bin": random_bytes(3 * 1024 * 1024, 0x5048)}


def kept_files():
    return {KEPT_SMALL: b"Kept through a crash and the boot after it.\n",
            KEPT_BIG: random_bytes(60 * 1024, 0x4B45),
            KEPT_HUGE: random_bytes(1100 * 4096, 0x4855)}


def load_mkgemfs():
    """tools/mkgemfs as a module: it can change an image the way only a
    crash would."""
    loader = importlib.machinery.SourceFileLoader("mkgemfs", MKGEMFS)
    module = types.ModuleType(loader.name)
    loader.exec_module(module)
    return module


def add_leftovers(path):
    """Put the kept files on a GemFS disk, then leave what a crash in the
    middle of writes and deletes can leave (docs/GEMFS.md, "Update order"):
    blocks and inodes marked used that no directory leads to. That is 21
    blocks and 4 inodes: 3 blocks of a write that never got to its inode,
    and three deletes that stopped once the entry was gone: /lost.txt (2
    blocks), /lostdir with a file in it (2 blocks) and /lostbig.bin (13
    blocks and its indirect block); and 1043 blocks and an inode more:
    /losthuge.bin, 1040 blocks with the indirect block, the double-indirect
    block and one table under it. Returns the inode of KEPT_BIG."""
    gemfs = load_mkgemfs()
    fs = gemfs.GemFS(path, writable=True)
    try:
        fs.mkdir("/kept")
        for name, data in kept_files().items():
            fs.put(name, data)
        for _ in range(3):
            fs.alloc_block()
        fs.sync_bitmap()
        fs.put("/lost.txt", random_bytes(5000, 1))
        fs.mkdir("/lostdir")
        fs.put("/lostdir/inner.txt", b"In a directory nothing leads to.\n")
        fs.put("/lostbig.bin", random_bytes(13 * gemfs.BLOCK, 2))
        fs.put("/losthuge.bin", random_bytes(1040 * gemfs.BLOCK, 3))
        for name in ("/lost.txt", "/lostdir", "/lostbig.bin", "/losthuge.bin"):
            fs.remove_entry(gemfs.ROOT, fs.resolve(name))
        return fs.resolve(KEPT_BIG)
    finally:
        fs.close()


def set_indirect(path, number, block):
    """Point the indirect block of inode `number` at `block`; returns the
    block it pointed at."""
    gemfs = load_mkgemfs()
    fs = gemfs.GemFS(path, writable=True)
    try:
        inode = fs.read_inode(number)
        old, inode.indirect = inode.indirect, block
        fs.write_inode(number, inode)
        return old
    finally:
        fs.close()


def make_data_disk(path, kind):
    """A 10 MB data disk: a fresh GemFS disk (tools/mkgemfs format), random
    bytes without any signature, or a GemFS disk whose superblock checksum
    no longer matches (one byte of the label changed)."""
    if kind == "unsigned":
        with open(path, "wb") as f:
            f.write(random_bytes(DATA_DISK_SIZE, 0x6E05))
        return
    result = mkgemfs("format", path, "--size", "10M")
    if result.returncode != 0:
        raise SmokeError("mkgemfs format: %s"
                         % result.stderr.decode(errors="replace").strip())
    if kind == "damaged":
        with open(path, "r+b") as f:
            f.seek(48)  # first byte of the label, covered by the checksum
            byte = f.read(1)
            f.seek(48)
            f.write(bytes([byte[0] ^ 0x20]))


# The system disk (kernel/include/boot_layout.h): the boot area in front
# of the GemFS partition, and where the kernel image starts
BOOT_AREA_SECTORS = 8192
KERNEL_LBA = 33
SECTOR = 512
# Stage 2 has two homes there; the loader record in sector 0 names the one
# in use. Stage 1 goes up to the disk signature.
STAGE2_HOMES = (1, 8160)
STAGE2_SECTORS = 32
LOADER_RECORD = 424
STAGE1_SIZE = 440


def prepare_system_disk(path, kind, no_fs):
    """GemFS on a copy of the system disk as a test wants it: fresh (as
    built), its partition random bytes ("unsigned"), its superblock
    checksum wrong ("damaged"), or no partition at all (no_fs)."""
    with open(path, "r+b") as f:
        if no_fs:
            f.seek(446)
            f.write(bytes(64))  # the partition table; the signature stays
            return
        f.seek(446 + 8)
        start, count = struct.unpack("<II", f.read(8))
        if kind == "unsigned":
            f.seek(start * SECTOR)
            f.write(random_bytes(count * SECTOR, 0x6E05))
        elif kind == "damaged":
            f.seek(start * SECTOR + 48)  # first byte of the label
            byte = f.read(1)
            f.seek(start * SECTOR + 48)
            f.write(bytes([byte[0] ^ 0x20]))


def boot_area(path):
    with open(path, "rb") as f:
        return f.read(BOOT_AREA_SECTORS * SECTOR)


def boot_sectors(area, lba, count):
    return bytes(area[lba * SECTOR:(lba + count) * SECTOR])


def loader_record(area):
    """Where stage 2 is and where the one before it is, or None on a disk
    from before GemOS 1.1.1, whose stage 2 is in the first home."""
    magic, now, previous = struct.unpack_from("<4sII", area, LOADER_RECORD)
    return (now, previous) if magic == b"GEML" else None


def disk_kernel(path):
    """The kernel image in the boot area of a system disk."""
    with open(path, "rb") as f:
        f.seek(KERNEL_LBA * SECTOR)
        header = f.read(12)
        if header[4:8] != b"GEMK":
            raise SmokeError("%s has no kernel in its boot area" % path)
        size = struct.unpack_from("<I", header, 8)[0]
        f.seek(KERNEL_LBA * SECTOR)
        return f.read(size)


def disk_version(path):
    """The version in that kernel's header (kernel/entry.S)."""
    return disk_kernel(path)[12:36].rstrip(b"\0").decode()


def this_version():
    with open(os.path.join(ROOT_DIR, "VERSION")) as f:
        return f.read().strip()


def copy_disk(source, target):
    """Preserve raw bytes and logical size without allocating runs of zeroes."""
    with open(source, "rb") as src, open(target, "wb") as dst:
        while chunk := src.read(65536):
            if chunk.count(0) == len(chunk):
                dst.seek(len(chunk), os.SEEK_CUR)
            else:
                dst.write(chunk)
        dst.truncate()


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def window_problem(image, window):
    """A window's bar is paper, or night for a console; the desktop is
    neither."""
    color = image.logical_rgb(window.title_bar())
    if DESIGN < 2 or min(color) >= 0xF8 or max(color) < 0x40:
        return None
    return "the bar is #%02x%02x%02x" % color


def interleaved_lines(text):
    bad = []
    for line in text.replace("\r", "").split("\n"):
        if not line.strip() or line.startswith("  "):
            continue
        tag = LOG_TAG.match(line)
        if not tag:
            bad.append(line)
        elif not line.startswith("[USER] ") and LOG_TAG.search(line, tag.end()):
            # [USER] lines carry text from user programs
            bad.append(line)
    return bad


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    fields = []
    pos = 0
    while len(fields) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            pos = data.index(b"\n", pos) + 1
            continue
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        fields.append(data[pos:end])
        pos = end
    pos += 1
    if fields[0] != b"P6" or int(fields[3]) != 255:
        raise SmokeError("unexpected screendump format %r" % fields[:4])
    width, height = int(fields[1]), int(fields[2])
    pixels = data[pos:pos + width * height * 3]
    if len(pixels) != width * height * 3:
        raise SmokeError("truncated screendump %s" % path)
    return width, height, pixels


def write_png(path, width, height, pixels):
    stride = width * 3
    raw = b"".join(b"\x00" + pixels[y * stride:(y + 1) * stride]
                   for y in range(height))

    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload +
                struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2,
                                           0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        f.write(chunk(b"IEND", b""))


# --bpp 16: the screen keeps 5 bits of red and blue and 6 of green, so
# colours compare after the same rounding (drivers/vbe.c drops the low bits)
COLOR_BITS = (8, 8, 8)


def rounded(color):
    return tuple(c >> (8 - bits) for c, bits in zip(color, COLOR_BITS))


def all_color(data, color):
    """Every pixel of raw screendump bytes has this colour (at the depth)."""
    if COLOR_BITS == (8, 8, 8):
        return data == bytes(color) * (len(data) // 3)
    want = rounded(color)
    return all(rounded(data[i:i + 3]) == want for i in range(0, len(data), 3))


def has_color(data, color):
    """Some pixel of raw screendump bytes has this colour (at the depth)."""
    if COLOR_BITS == (8, 8, 8):
        return bytes(color) in data
    want = rounded(color)
    return any(rounded(data[i:i + 3]) == want for i in range(0, len(data), 3))


class Rgb(tuple):
    """A pixel colour; == compares at the screen's colour depth."""

    def __eq__(self, other):
        if isinstance(other, tuple) and len(other) == 3:
            return rounded(self) == rounded(other)
        return tuple.__eq__(self, other)

    def __ne__(self, other):
        return not self.__eq__(other)

    __hash__ = tuple.__hash__


class Image:
    def __init__(self, width, height, pixels):
        self.width = width
        self.height = height
        self.pixels = pixels

    def rgb(self, x, y):
        i = (y * self.width + x) * 3
        return Rgb(self.pixels[i:i + 3])

    def logical_rgb(self, point):
        return self.rgb(point[0] * UI_SCALE, point[1] * UI_SCALE)

    def logical_area(self, box):
        x0, y0, x1, y1 = [v * UI_SCALE for v in box]
        return b"".join(
            self.pixels[(y * self.width + x0) * 3:(y * self.width + x1) * 3]
            for y in range(y0, y1))


class Monitor:
    """Minimal QEMU HMP client."""

    PROMPT = b"(qemu) "

    def __init__(self, address, timeout=30.0, process=None):
        deadline = time.monotonic() + timeout
        family = socket.AF_INET if isinstance(address, tuple) else socket.AF_UNIX
        while True:
            self.sock = socket.socket(family, socket.SOCK_STREAM)
            try:
                self.sock.connect(address)
                break
            except OSError:
                self.sock.close()
                if process is not None and process.poll() is not None:
                    raise SmokeError(f"QEMU launcher exited with status {process.returncode} before the monitor opened")
                if time.monotonic() > deadline:
                    raise SmokeError("QEMU monitor socket did not appear")
                time.sleep(0.1)
        self.sock.settimeout(15.0)
        self._read_until_prompt()

    def _read_until_prompt(self):
        data = b""
        while not data.endswith(self.PROMPT):
            chunk = self.sock.recv(65536)
            if not chunk:
                raise SmokeError("QEMU monitor closed the connection")
            data += chunk
        return data

    def cmd(self, line):
        self.sock.sendall(line.encode() + b"\n")
        return self._read_until_prompt()

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


class Pointer:
    """Tracks the logical cursor position. QEMU queues only a few PS/2
    packets per event, so the pointer moves in small steps."""

    STEP = 40

    def __init__(self, monitor):
        self.monitor = monitor
        self.x = None
        self.y = None

    def home(self):
        logical = max(SCREEN_SIZE) // UI_SCALE
        for _ in range(logical // self.STEP + 6):
            self.monitor.cmd("mouse_move -%d -%d" % (self.STEP, self.STEP))
            time.sleep(0.02)
        self.x, self.y = 0, 0

    def move_to(self, point):
        point = tuple(max(0, min(p, extent // UI_SCALE - 1))
                      for p, extent in zip(point, SCREEN_SIZE))
        dx, dy = point[0] - self.x, point[1] - self.y
        while dx or dy:
            sx = max(-self.STEP, min(self.STEP, dx))
            sy = max(-self.STEP, min(self.STEP, dy))
            self.monitor.cmd("mouse_move %d %d" % (sx, sy))
            time.sleep(0.02)
            dx -= sx
            dy -= sy
        self.x, self.y = point

    def click(self, button=1):
        self.press(button)
        self.release()

    def double_click(self):
        self.click()
        self.click()

    def press(self, button=1):
        self.monitor.cmd("mouse_button %d" % button)
        time.sleep(0.15)

    def release(self):
        self.monitor.cmd("mouse_button 0")
        time.sleep(0.15)


class Smoke:
    def __init__(self, args):
        # tools/test_rust_userland.py and tools/test_qemu_package.py build
        # their own arguments without the options added since
        for name in ("upgrade_from", "disk_size"):
            if not hasattr(args, name):
                setattr(args, name, None)
        self.args = args
        self.out = os.path.abspath(args.out)
        self.results = []
        self.qemu = None
        self.monitor = None
        self.sockdir = None
        self.serial_log = os.path.join(self.out, "serial.log")
        self.deadline = time.monotonic() + args.timeout
        self.disks = {}   # name -> image file: boot, data, spare
        self.hashes = {}  # name -> SHA-256 before the test

    # -- reporting ---------------------------------------------------------
    def check(self, ok, name, detail=""):
        self.results.append((ok, name, detail))
        line = "%s  %s" % ("PASS" if ok else "FAIL", name)
        if detail:
            line += "  (%s)" % detail
        print(line, flush=True)
        return ok

    # -- disks ---------------------------------------------------------------
    def prepare_disks(self):
        if not os.path.isfile(self.args.image):
            raise SmokeError("disk image %s not found, run make all"
                             % self.args.image)
        if os.path.isdir(self.out):
            shutil.rmtree(self.out)
        os.makedirs(self.out)
        self.disks["boot"] = os.path.join(self.out,
                                          os.path.basename(self.args.image))
        copy_disk(self.args.upgrade_from or self.args.image, self.disks["boot"])
        if getattr(self.args, "install", False):
            # the image is the install floppy; the disk starts empty
            self.disks["data"] = os.path.join(self.out, "target.img")
            with open(self.disks["data"], "wb") as f:
                f.truncate(INSTALL_DISK_SIZE)
        elif self.args.boot == "cdrom":
            # the CD is read only: GemFS lives on a disk of its own
            if not self.args.no_data_disk:
                self.disks["data"] = os.path.join(self.out, "data.img")
                make_data_disk(self.disks["data"], self.args.data_disk)
        else:
            # one disk: the boot area and GemFS in its partition
            prepare_system_disk(self.disks["boot"], self.args.data_disk,
                                self.args.no_data_disk)
            self.disks["data"] = self.disks["boot"]
            self.resize_disk(0)
        if getattr(self.args, "packages", False):
            self.prepare_packages()
        if self.args.upgrade_from:
            self.prepare_upgrade()
        if self.args.selftest:
            # a disk without GemFS: the ATA driver must refuse to write it
            self.disks["spare"] = os.path.join(self.out, "spare.img")
            with open(self.disks["spare"], "wb") as f:
                f.write(random_bytes(SPARE_DISK_SIZE, 0x5A5E))

    def prepare_packages(self):
        """The USB stick for --packages: GEMOS.GPK (the kernel of this disk
        with TEST_SYSTEM_VERSION in its header) and the Mac's "._" file
        next to it; the CD: HELLO.GPK (ABOUT.ELF as the app "hello" 1.0.0);
        the floppy: BROKEN.GPK ("hello" 1.1.0 with one byte of its program
        changed, so its checksum fails)."""
        def tool(*args):
            result = subprocess.run([sys.executable] + list(args),
                                    capture_output=True)
            if result.returncode:
                raise SmokeError(result.stderr.decode(errors="replace").strip())

        kernel = os.path.join(self.out, "kernel.bin")
        with open(kernel, "wb") as f:
            f.write(disk_kernel(self.disks["boot"]))
        program = os.path.join(self.out, "HELLO.ELF")
        shutil.copyfile(os.path.join(os.path.dirname(self.args.image),
                                     "about.elf"), program)
        files = {name: os.path.join(self.out, name)
                 for name in ("GEMOS.GPK", "HELLO.GPK", "BROKEN.GPK")}
        tool(MKGPK, "system", files["GEMOS.GPK"], kernel,
             "--version", TEST_SYSTEM_VERSION)
        for name, version in (("HELLO.GPK", "1.0.0"), ("BROKEN.GPK", "1.1.0")):
            tool(MKGPK, "app", files[name], program, "--name", "hello",
                 "--title", "Hello", "--version", version,
                 "--program", "HELLO.ELF")
        with open(files["BROKEN.GPK"], "r+b") as f:
            f.seek(-100, os.SEEK_END)
            byte = f.read(1)
            f.seek(-100, os.SEEK_END)
            f.write(bytes([byte[0] ^ 0xFF]))
        self.disks["stick"] = os.path.join(self.out, "stick.img")
        tool(MKSTICK, self.disks["stick"], files["GEMOS.GPK"], "--mac-junk")
        self.disks["cd"] = os.path.join(self.out, "packages.iso")
        tool(MKISO, self.disks["cd"], files["HELLO.GPK"], "--label", "PACKAGES")
        self.disks["floppy"] = os.path.join(self.out, "floppy.img")
        tool(MKFLOPPY, self.disks["floppy"], files["BROKEN.GPK"],
             "--label", "PACKAGES")
        with open(files["GEMOS.GPK"], "rb") as f:
            package = f.read()
        self.test_kernel = package[128 + 64:]  # one file, right after the table
        with open(program, "rb") as f:
            self.hello_program = f.read()

    def prepare_upgrade(self):
        """--upgrade-from: the old system's disk gets files of its user, and
        the USB stick the GEMOS.GPK of this build, as the user copies it
        from the release."""
        disk = self.disks["data"]
        filesystem = load_mkgemfs().GemFS(disk)
        try:
            self.old_fs_version = filesystem.version
        finally:
            filesystem.close()
        for name, data in upgrade_files().items():
            host = os.path.join(self.out, os.path.basename(name))
            with open(host, "wb") as f:
                f.write(data)
            if name == "/Home/kept/small.txt":
                # the old kernel makes /Home at its first mount, if missing
                mkgemfs("mkdir", disk, "/Home")
                mkgemfs("mkdir", disk, "/Home/kept")
            result = mkgemfs("put", disk, host, name)
            if result.returncode:
                raise SmokeError(result.stderr.decode(errors="replace").strip())
        package = os.path.join(os.path.dirname(self.args.image), "GEMOS.GPK")
        self.disks["stick"] = os.path.join(self.out, "stick.img")
        result = subprocess.run([sys.executable, MKSTICK, self.disks["stick"],
                                 package], capture_output=True)
        if result.returncode:
            raise SmokeError(result.stderr.decode(errors="replace").strip())
        self.new_version = this_version()

    def upgrade(self):
        """The old system installs this build's GEMOS.GPK from the stick."""
        line = self.open_versions("old system")
        text = self.log_text()
        self.check("[VERSIONS] USB: 1 package(s), 1 to install" in text,
                   "upgrade: the old Version Manager offers GemOS %s from "
                   "the USB stick" % self.new_version, line)
        self.versions_key(
            "ret", r"\[PKG\] Installed GemOS %s: \d+ bytes of kernel"
            % re.escape(self.new_version),
            "upgrade: Enter installs it into the boot area")

    def check_upgraded(self):
        """The second boot: the new kernel on the old disk."""
        text = self.log_text()
        self.check(re.search(r"\[BOOT\] GemOS %s\r?\n"
                             % re.escape(self.new_version), text),
                   "upgrade: the next start runs GemOS %s" % self.new_version)
        self.check("[GemFS] Mounted GemFS v%d" % self.old_fs_version in text,
                   "upgrade: the old GemFS v%d disk mounts as it is" % self.old_fs_version)
        programs = re.search(r"\[PROC\] Programs on GemFS: (\d+) seeded, (\d+) up to date", text)
        self.check(programs is not None and sum(map(int, programs.groups())) == 4,
                   "upgrade: all four built-in programs are current on GemFS",
                   programs.group(0) if programs else "")

    def check_upgrade_files(self):
        disk = self.disks["data"]
        old, new, now = (boot_area(p) for p in (self.args.upgrade_from,
                                                self.args.image, disk))
        # the new kernel puts its loader next to the one that started it
        before = (loader_record(old) or STAGE2_HOMES)[0]
        home = STAGE2_HOMES[before == STAGE2_HOMES[0]]
        self.check(loader_record(now) == (home, before) and
                   now[:LOADER_RECORD] == new[:LOADER_RECORD] and
                   boot_sectors(now, home, STAGE2_SECTORS) ==
                   boot_sectors(new, STAGE2_HOMES[0], STAGE2_SECTORS),
                   "upgrade: the disk has the new loader in sector %d" % home,
                   "record %s" % (loader_record(now),))
        self.check(boot_sectors(now, before, STAGE2_SECTORS) ==
                   boot_sectors(old, before, STAGE2_SECTORS),
                   "upgrade: the old stage 2 is still in sector %d" % before)
        self.check(now[STAGE1_SIZE:SECTOR] == old[STAGE1_SIZE:SECTOR],
                   "upgrade: the partition table is unchanged")
        self.check(disk_kernel(disk) == disk_kernel(self.args.image),
                   "upgrade: the boot area holds the exact new kernel")
        for path, data in upgrade_files().items():
            result = mkgemfs("cat", disk, path)
            self.check(result.returncode == 0 and result.stdout == data,
                       "upgrade: %s is as it was before the update" % path)

    def prepare_explorer_directory(self):
        disk = self.disks.get("data")
        if not disk:
            raise SmokeError("the editor test needs a GemFS disk")
        note = os.path.join(self.out, "fixture.txt")
        with open(note, "w") as stream:
            stream.write("Explorer pagination test.\n")

        def require(*args):
            result = mkgemfs(*args)
            if result.returncode:
                raise SmokeError(result.stderr.decode(errors="replace").strip())

        require("mkdir", disk, EXPLORER_HOME)
        require("mkdir", disk, EXPLORER_DIR)
        big = os.path.join(self.out, "big.txt")
        with open(big, "wb") as stream:
            stream.write(EDITOR_BIG_TEXT)
        require("put", disk, big, EDITOR_BIG_FILE)
        for index in range(1, EXPLORER_ITEMS + 1):
            name = "NOTE-%03d.TXT" % index
            if index == 1:
                name = "NOTE-001-" + "W" * 40 + ".TXT"
            require("put", disk, note, EXPLORER_DIR + "/" + name)

    def prepare_explorer_names(self):
        disk = self.disks.get("data")
        if not disk or self.args.data_disk != "gemfs":
            raise SmokeError("the Explorer test needs a GemFS disk")
        mkgemfs("mkdir", disk, EXPLORER_HOME).check_returncode()
        mkgemfs("mkdir", disk, EXPLORER_HOME + "/Work").check_returncode()
        for name, data in RENAME_FILES.items():
            source = os.path.join(self.out, name)
            with open(source, "wb") as stream:
                stream.write(data)
            mkgemfs("put", disk, source, EXPLORER_HOME + "/Work/" + name).check_returncode()

    def install(self, boot):
        """--install: GemOS Setup from the install floppy, then the
        installed disk on its own."""
        text = self.log_text()
        cd = self.args.boot == "cdrom"
        if boot == 2:
            self.check(re.search(r"\[BOOT\] Boot drive 0x00000080", text),
                       "install: the next start comes from the hard disk")
            self.check(re.search(r"\[GemFS\] Mounted GemFS v4 on [^\n]*\(partition "
                                 r"from sector 8192\): 61440 KB", text),
                       "install: GemFS in the partition fills the rest of the "
                       "disk (60 MB)")
            self.check(re.search(r"\[PROC\] Programs on GemFS: 4 seeded", text) and
                       "[SETUP]" not in text,
                       "install: the installed system seeds its programs, no "
                       "setup mode")
            if cd:
                line = self.open_versions("from the CD")
                self.check(re.search(r"\[VERSIONS\] CD: 1 package\(s\), 0 to "
                                     r"install", self.log_text()),
                           "install: Version Manager reads GEMOS.GPK from the "
                           "CD: the version that runs", line)
            return
        if cd:
            self.check(re.search(r"\[BOOT\] Started from a CD \((no|floppy) emulation\)", text) and
                       re.search(r"\[ATAPI\] secondary master: [^\n]*, CD drive",
                                 text),
                       "install: the BIOS starts the CD and the kernel finds the drive")
        self.check("[GemFS] Setup mode: no disk mounted" in text and
                   (cd or re.search(r"\[BOOT\] Boot drive 0x00000000", text)),
                   "install: started from the %s, GemOS mounts no disk"
                   % ("CD" if cd else "floppy"))
        found = self.wait_for(
            lambda t: re.search(r"\[WINDOW\] Opened PID=\d+ handle=\d+ " +
                                Window.GEOMETRY, t) and
            "[INSTALLER] Disks: 1" in t, self.args.app_timeout)
        if not self.check(bool(found), "install: GemOS Setup opens by itself "
                          "and finds the disk"):
            raise SmokeError("GemOS Setup did not open")
        window = Window.parse(re.search(r"\[WINDOW\] Opened PID=\d+ handle=\d+ " +
                                        Window.GEOMETRY, self.log_text()))
        self.check_window_drawn("GemOS Setup", window, "setup-choose")

        def key(name, expect, what, timeout=None):
            since = len(self.log_text())
            self.monitor.cmd("sendkey %s" % name)
            hit = self.wait_for(lambda t: re.search(expect, t[since:]),
                                timeout or self.args.app_timeout)
            self.check(bool(hit), what, hit.group(0) if hit else
                       "no line matching %s" % expect)
            return hit

        key("ret", r"\[INSTALLER\] Confirm QEMU HARDDISK",
            "install: Enter on the empty disk asks before erasing it")
        time.sleep(0.5)  # the line comes before the frame
        self.screendump("setup-confirm")
        key("ret", r"\[SETUP\] Installed GemOS [^ ]+ on QEMU HARDDISK: 64 MB, "
            r"GemFS 60 MB", "install: Enter installs GemOS on the disk", 120)
        source = "the CD" if cd else "the floppy"
        self.check(re.search(r"\[SETUP\] Installing GemOS [^ ]+ from %s on"
                             % source, self.log_text()),
                   "install: Setup reads the boot area from %s" % source)
        if cd:
            ejected = self.wait_for(
                lambda t: "[SETUP] Ejected the install CD" in t,
                self.args.app_timeout)
            block = self.monitor.cmd("info block")
            if isinstance(block, bytes):
                block = block.decode(errors="replace")
            tray = re.search(r"ide1-cd0[^\n]*\n(?:[ \t][^\n]*\n)*", block)
            self.check(bool(ejected) and tray is not None and
                       "tray open" in tray.group(0),
                       "install: the CD drive opens after the install",
                       tray.group(0).strip() if tray else block.strip())
        self.wait_for(lambda t: "[INSTALLER] Installed on" in t,
                      self.args.app_timeout)
        time.sleep(0.5)
        self.screendump("setup-done")
        self.scan_log()
        since = len(self.log_text())
        self.monitor.cmd("sendkey ret")
        limit = time.monotonic() + 30
        while self.qemu.poll() is None and time.monotonic() < limit:
            time.sleep(0.2)
        self.check(self.qemu.poll() is not None and
                   "[POWER] Restarting" in self.log_text()[since:],
                   "install: Restart restarts the machine (QEMU -no-reboot "
                   "exits)")

    def check_install(self):
        """On the host: the disk is a GemOS system disk."""
        disk = self.disks["data"]
        if self.args.boot == "cdrom":
            floppy = subprocess.run([sys.executable, MKISO, "cat",
                                     self.disks["boot"], "INSTALL.IMG"],
                                    capture_output=True, check=True).stdout
        else:
            with open(self.disks["boot"], "rb") as f:
                floppy = f.read()
        size = struct.unpack_from("<I", floppy, KERNEL_LBA * SECTOR + 8)[0]
        kernel = floppy[KERNEL_LBA * SECTOR:KERNEL_LBA * SECTOR + size]
        self.check(disk_kernel(disk) == kernel and
                   boot_area(disk)[SECTOR:KERNEL_LBA * SECTOR] ==
                   floppy[SECTOR:KERNEL_LBA * SECTOR] and
                   boot_area(disk)[:446] == floppy[:446],
                   "install: the disk starts with the boot loader and the "
                   "kernel of the install image")
        with open(disk, "rb") as f:
            first = f.read(SECTOR)
        start, count = struct.unpack_from("<II", first, 446 + 8)
        self.check(first[446 + 4] == 0x7F and start == BOOT_AREA_SECTORS and
                   count == INSTALL_DISK_SIZE // SECTOR - BOOT_AREA_SECTORS and
                   first[510:] == b"\x55\xaa",
                   "install: partition 1 is GemFS from sector 8192 to the end",
                   "type 0x%02X, %d sectors from %d" % (first[446 + 4], count,
                                                        start))

    def disk_hash(self, name):
        """SHA-256 of a disk image; "boot" on the system disk is only its
        boot area (GemFS behind it changes in every run)."""
        path = self.disks[name]
        if name == "boot" and self.args.boot != "cdrom":
            return hashlib.sha256(boot_area(path)).hexdigest()
        return sha256(path)

    def snapshot_disks(self):
        self.hashes = {name: self.disk_hash(name) for name in self.disks}
        if "files" in self.args.expect_unchanged:
            self.original_files = gemfs_content(self.disks["data"])

    def check_gemfs(self, when):
        if self.args.no_data_disk or self.args.data_disk != "gemfs":
            return True
        result = mkgemfs("check", self.disks["data"])
        output = result.stdout.decode(errors="replace").strip()
        errors = result.stderr.decode(errors="replace").strip()
        return self.check(result.returncode == 0,
                          "disk: tools/mkgemfs check %s" % when,
                          (output or errors).splitlines()[-1]
                          if (output or errors) else "")

    def check_disks(self):
        """After the last QEMU run: the GemFS disk is consistent, and the
        disks that had to stay untouched are byte for byte the same."""
        self.check_gemfs("after the test")
        if self.args.editor:
            self.check_editor_files()
        if self.args.leftovers:
            for path, data in kept_files().items():
                result = mkgemfs("cat", self.disks["data"], path)
                self.check(result.returncode == 0 and result.stdout == data,
                           "disk: %s is as it was before the crash" % path)
        unchanged = list(self.args.expect_unchanged)
        if self.args.selftest:
            unchanged.append("spare")
        for name in unchanged:
            if name == "files":
                self.check(self.original_files == gemfs_content(self.disks["data"]),
                           "disk: files outside the boot log are unchanged")
                continue
            if name not in self.disks:
                self.check(False, "disk: %s image unchanged" % name,
                           "no %s disk in this run" % name)
                continue
            after = self.disk_hash(name)
            self.check(after == self.hashes[name],
                       "disk: %s image unchanged" % name,
                       "sha256 %s" % after[:16] if after == self.hashes[name]
                       else "sha256 %s before, %s after"
                       % (self.hashes[name][:16], after[:16]))

    def resize_disk(self, step):
        """--disk-size: the system disk grows to its step-th size (the
        first before any boot, the second after --preboot), with zeros: the
        room GemFS grows into at mount."""
        sizes = [int(size) for size in self.args.disk_size.split(",")] \
            if self.args.disk_size else []
        if step < len(sizes):
            with open(self.disks["boot"], "r+b") as f:
                f.truncate(sizes[step] * 1024 * 1024)

    def preboot(self):
        """Boot once on the new disks until the kernel has put its programs
        on GemFS, then shut down: the test runs on the second boot."""
        self.start_qemu("preboot-serial.log")
        try:
            done = self.wait_for(lambda t: "[PROC] Programs on GemFS" in t or
                                 "[PROC] No file system" in t,
                                 self.args.boot_timeout)
            self.check(bool(done), "preboot: the first boot seeded the "
                       "programs and was shut down")
        finally:
            self.stop_qemu()
        self.check_gemfs("after the first boot")
        self.resize_disk(1)

    def crash_leftovers(self):
        """Leave on the data disk what a crash can leave, and make the
        blocks of one file unreadable: its indirect block points outside
        the data area. The kernel cannot tell then what belongs to whom, so
        a boot must free nothing and write nothing. The test runs on the
        next boot, with the pointer back, which frees all the leftovers."""
        data = self.disks["data"]
        big = add_leftovers(data)
        indirect = set_indirect(data, big, 0)
        before = sha256(data)
        self.start_qemu("leftovers-serial.log")
        try:
            done = self.wait_for(lambda t: "[BOOTLOG] GemFS check incomplete; skipped" in t,
                                 self.args.boot_timeout)
        finally:
            self.stop_qemu()
        line = re.search(r"\[GemFS\] Nothing reclaimed: [^\n]*",
                         self.log_text())
        self.check(bool(done) and line is not None and
                   "a bad block pointer" in line.group(0),
                   "leftovers: a boot that cannot map the blocks of a file "
                   "frees nothing", line.group(0) if line else "no such line")
        self.check(sha256(data) == before,
                   "leftovers: ... and writes nothing to the disk")
        set_indirect(data, big, indirect)

    # -- QEMU ----------------------------------------------------------------
    def start_qemu(self, serial="serial.log"):
        qemu = shutil.which(os.environ.get("QEMU", "qemu-system-i386"))
        if not qemu:
            raise SmokeError("qemu-system-i386 not found (set QEMU=...)")

        self.serial_log = os.path.join(self.out, serial)
        # unix socket paths are limited to ~108 bytes; keep it short
        self.sockdir = tempfile.mkdtemp(prefix="gemos-smoke-")
        sock = os.path.join(self.sockdir, "hmp.sock")
        cmd = [qemu]
        disk = "file=%s,if=ide,index=%d,format=raw"
        if getattr(self.args, "install", False) and self.args.boot == "cdrom":
            # the BIOS tries the disk first: empty at first, then installed
            cmd += ["-drive", CD_DRIVE % self.disks["boot"], "-boot", "order=cd"]
            names = ("data",)
        elif getattr(self.args, "install", False):
            cmd += ["-drive", "file=%s,if=floppy,index=0,format=raw"
                    % self.disks["boot"], "-boot", "order=ca"]
            names = ("data",)
        elif self.args.boot == "cdrom":
            cmd += ["-drive", "file=%s,if=ide,index=2,media=cdrom,readonly=on,format=raw"
                    % self.disks["boot"], "-boot", "d"]
            names = ("data", "spare")
        else:
            names = ("boot", "spare")
            cmd += ["-boot", "c"]
        index = 0
        for name in names:
            if name in self.disks:
                path = self.disks[name]
                fault_config = getattr(self.args, "boot_write_fault", None)
                if name == "boot" and fault_config:
                    path = f"blkdebug:{fault_config}:{path}"
                drive = disk % (path, index)
                if path != self.disks[name]:
                    drive += ",werror=report"
                if self.disks[name] == self.disks.get("data") and \
                        self.args.slow_writes:
                    drive += ",throttling.iops-write=%d" % self.args.slow_writes
                cmd += ["-drive", drive]
                index += 1
        if "floppy" in self.disks:
            cmd += ["-drive", "file=%s,if=floppy,index=0,format=raw"
                    % self.disks["floppy"]]
        if "cd" in self.disks:
            cmd += ["-drive", CD_DRIVE % self.disks["cd"]]
        if "stick" in self.disks:
            controller = getattr(self.args, "usb_controller", "ohci")
            model = "piix3-usb-uhci" if controller == "uhci" else "pci-ohci"
            bus = controller + ".0"
            cmd += ["-device", f"{model},id={controller}",
                    "-drive", "if=none,id=stick,format=raw,file=%s" % self.disks["stick"]]
            port = "1"
            for depth in range(getattr(self.args, "usb_hubs", 0)):
                cmd += ["-device", f"usb-hub,bus={bus},port={port},id=testhub{depth}"]
                port += ".1"
            cmd += ["-device", f"usb-storage,bus={bus},port={port},drive=stick,id=stickdev"]
        if self.args.no_acpi:
            # no ACPI power management, so no port turns the machine off
            cmd += ["-machine", "pc,acpi=off"]
        if self.args.vga_mem:
            # (-global VGA.vgamem_mb leaves the machine without a VGA)
            cmd += ["-vga", "none",
                    "-device", "VGA,vgamem_mb=%d" % self.args.vga_mem]
        if self.args.cpu:
            cmd += ["-cpu", self.args.cpu]
        cmd += getattr(self.args, "qemu_args", [])
        now = time.gmtime()
        base = getattr(self.args, "rtc_base", None)
        if base is None:
            base = "%04d-%02d-%02dT%02d:%02d:%02d" % (now[:5] + (60 - CLOCK_FLIP,))
        cmd += ["-rtc", "base=" + base]
        self.clock_flip_at = time.monotonic() + CLOCK_FLIP
        cmd += [
            "-m", "%dM" % self.args.memory,
            "-display", "none",
            "-serial", "file:%s" % self.serial_log,
            "-monitor", "unix:%s,server,nowait" % sock,
            "-no-reboot",
        ]
        print("qemu: %s" % " ".join(cmd), flush=True)
        self.qemu_log = open(os.path.join(
            self.out, serial.replace("serial", "qemu")), "wb")
        self.qemu = subprocess.Popen(cmd, stdin=subprocess.DEVNULL,
                                     stdout=self.qemu_log,
                                     stderr=subprocess.STDOUT)
        self.monitor = Monitor(sock, process=self.qemu)
        self.pointer = Pointer(self.monitor)

    def stop_qemu(self):
        if self.monitor:
            try:
                self.monitor.sock.sendall(b"quit\n")
            except OSError:
                pass
            self.monitor.close()
        if self.qemu and self.qemu.poll() is None:
            try:
                self.qemu.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.qemu.kill()
                self.qemu.wait()
        if self.sockdir:
            shutil.rmtree(self.sockdir, ignore_errors=True)
        self.monitor = None
        self.sockdir = None

    def log_text(self):
        try:
            with open(self.serial_log, "rb") as f:
                return f.read().decode("utf-8", errors="replace")
        except FileNotFoundError:
            return ""

    def wait_for(self, predicate, timeout):
        limit = min(time.monotonic() + timeout, self.deadline)
        while True:
            result = predicate(self.log_text())
            if result:
                return result
            if self.qemu.poll() is not None:
                raise SmokeError("QEMU exited with status %d"
                                 % self.qemu.returncode)
            now = time.monotonic()
            if now >= self.deadline:
                raise SmokeError("overall smoke deadline exhausted while waiting for the guest")
            if now >= limit:
                return None
            time.sleep(0.2)

    def screendump(self, name, save=True):
        ppm = os.path.join(self.out, name + ".ppm")
        monitor_path = ppm.replace(os.sep, "/").replace("\\", "\\\\").replace('"', '\\"')
        self.monitor.cmd('screendump "%s"' % monitor_path)
        width, height, pixels = read_ppm(ppm)
        if save:
            write_png(os.path.join(self.out, name + ".png"), width, height,
                      pixels)
        os.remove(ppm)
        return Image(width, height, pixels)

    def watch_screen(self, shot, problem, timeout):
        """Take screendumps until problem(image) returns None or the timeout
        passes. No input is sent: the frame has to appear by itself."""
        start = time.monotonic()
        while True:
            image = self.screendump(shot, save=False)
            issue = problem(image)
            elapsed = time.monotonic() - start
            if issue is None or elapsed > timeout:
                write_png(os.path.join(self.out, shot + ".png"), image.width,
                          image.height, image.pixels)
                return issue, elapsed
            time.sleep(0.1)

    # -- test steps ----------------------------------------------------------
    def boot(self):
        start = time.monotonic()
        found = self.wait_for(
            lambda t: "[BOOT] Window Manager Active" in t, self.args.boot_timeout)
        global DESIGN
        area = re.search(r"\[WM\] Work area x=0 y=(\d+) w=\d+ h=(\d+)", self.log_text())
        if area:
            dock = SCREEN_SIZE[1] // UI_SCALE - int(area.group(2))
            DESIGN = 0 if area.group(1) != "0" else 2 if dock == DOCK_HEIGHT else 1
        if found:
            self.pointer.home()
        return self.check(bool(found), "boot: [BOOT] Window Manager Active",
                          "%.1f s" % (time.monotonic() - start))

    # -- GemOS 2.0: programs start from Start, by name -------------------------
    OPENED = r"\[(?:CONSOLE|WINDOW)\] Opened PID=(\d+) handle=\d+ " + Window.GEOMETRY

    def desktop(self):
        """The colour of the system fills the screen and the dock is white."""
        width, height = (v // UI_SCALE for v in SCREEN_SIZE)

        def problem(image):
            if (image.width, image.height) != SCREEN_SIZE:
                return "screen is %dx%d" % (image.width, image.height)
            if DESIGN < 2:  # an older system, before its update
                return None if image.logical_rgb((width // 2, height - 8)) != (0, 0, 0) else "no taskbar"
            for name, point in (("top", (300, 5)), ("middle", (width - 25, height // 2))):
                red, green, blue = image.logical_rgb(point)
                if not (green > red + 20 and green > blue):
                    return "the %s is #%02x%02x%02x, not emerald" % (name, red, green, blue)
            dock = image.logical_rgb((width // 2, height - 11))
            return None if dock == PAPER_RGB else "the dock is #%02x%02x%02x" % dock

        issue, seconds = self.watch_screen("desktop", problem, DESKTOP_TIMEOUT)
        return self.check(issue is None, "desktop: the screen shows the desktop and the dock",
                          issue or "desktop.png, %.1f s" % seconds)

    def launch_menu(self, label, menu=None, item=None):
        """Start a program by its name. menu and item: where GemOS 1.0 and
        older have it."""
        if DESIGN == 2:
            self.monitor.cmd("sendkey ctrl-esc 40")
            time.sleep(0.15)
        elif DESIGN == 1:
            self.pointer.home()
            self.pointer.move_to((26, SCREEN_SIZE[1] // UI_SCALE - 22))
            self.pointer.click()
        else:
            self.pointer.home()
            self.pointer.move_to(menu)
            self.pointer.click()
            time.sleep(0.4)
            self.pointer.move_to(item)
            self.pointer.click()
            return
        for key in key_names(label):
            self.monitor.cmd("sendkey %s 60" % key)
            time.sleep(0.10)
        self.monitor.cmd("sendkey ret")

    def opened_by(self, action, what):
        """action() opens a program's window: its PID and the window, once
        it is on the screen."""
        before = len(re.findall(self.OPENED, self.log_text()))
        action()
        opened = self.wait_for(lambda t: list(re.finditer(self.OPENED, t))[before:],
                               self.args.app_timeout)
        if not opened:
            raise SmokeError("%s opened no window" % what)
        window = Window.parse(opened[0])
        issue, seconds = self.watch_screen(what.lower().replace(" ", "-"),
                                           lambda image: window_problem(image, window), WINDOW_TIMEOUT)
        self.check(issue is None, "%s: the window is on the screen" % what,
                   issue or "%.1f s, no input" % seconds)
        time.sleep(0.3)  # the first frame of the program itself
        return opened[0].group(1), window

    def console_window(self, pid):
        """The window of a program, from its "Opened" line."""
        for match in re.finditer(self.OPENED, self.log_text()):
            if match[1] == str(pid):
                return Window.parse(match)
        raise SmokeError("no window geometry in the log for PID=%s" % pid)

    def open_program(self, name):
        return self.opened_by(lambda: self.launch_menu(PROGRAMS[name]), name)

    def ended(self, pid, what, since=0):
        """The program ended with exit=0."""
        reap_re = re.compile(r"\[PROC\] Reaped PID=%s exit=(-?\d+)" % pid)
        reaped = self.wait_for(lambda t: reap_re.search(t, since), self.args.app_timeout)
        if not self.check(bool(reaped) and reaped.group(1) == "0", what, "PID=%s exit=%s" % (
                pid, reaped.group(1) if reaped else "none")):
            raise SmokeError("PID=%s did not end" % pid)

    def check_window_drawn(self, name, window, shot=None):
        shot = shot or name.split(".")[0].lower()
        issue, seconds = self.watch_screen(shot, lambda image: window_problem(image, window), WINDOW_TIMEOUT)
        return self.check(issue is None, "%s: window on screen" % name,
                          "%s.png, %s" % (shot, issue or "%.1f s, no input" % seconds))

    def click_at(self, point, button=1):
        self.pointer.move_to(point)
        self.pointer.click(button)

    def park(self):
        """The pointer where it lies on nothing and lights nothing."""
        self.pointer.move_to((8, SCREEN_SIZE[1] // UI_SCALE - 70))

    def clicking(self, point):
        return lambda: self.click_at(point)

    def frame_counts(self, wait=True):
        """Full, partial and cursor frames so far, from the last "[GFX]
        Frames" line once the GUI loop has had the time to log every frame
        drawn. Without wait, the last line as it is: enough for the full
        count when no full frame was drawn in the last two seconds."""
        if wait:
            time.sleep(FRAMES_LOG_DELAY)
        found = FRAMES_RE.findall(self.log_text())
        return tuple(int(v) for v in found[-1]) if found else (0, 0, 0)

    def same_as_full(self, name, what):
        """What partial frames left on the screen is what a full frame draws
        (the clock may have shown a new minute meanwhile)."""
        time.sleep(0.4)
        partial = self.screendump(name + "-partial")
        full0, _, _ = self.frame_counts(wait=False)
        self.monitor.cmd("sendkey ctrl-alt-f12")
        if not self.wait_for(lambda t: (FRAMES_RE.findall(t) or [(0,)])[-1][0] != str(full0), 6.0):
            raise SmokeError("frames: explicit compositor refresh drew no full frame")
        full = self.screendump(name + "-full")
        width, height = (v // UI_SCALE for v in SCREEN_SIZE)
        dock = height - DOCK_HEIGHT
        differ = sum(pixels_changed(partial.logical_area(area), full.logical_area(area))
                     for area in ((0, 0, width, dock), (0, dock, width - 108, height)))
        self.check(differ == 0, "frames: %s: the screen is what a full frame draws" % what,
                   "%s-partial.png, %s-full.png, %d pixels differ" % (name, name, differ))

    def cursor_frames(self):
        """A mouse move that changes nothing else draws only the cursor."""
        full0, partial0, cursor0 = self.frame_counts()
        self.pointer.home()
        for point in CURSOR_PATH:
            self.pointer.move_to(point)
        full1, partial1, cursor1 = self.frame_counts()
        # a new minute on the clock may take one partial frame
        self.check(full1 == full0 and partial1 - partial0 <= 1 and cursor1 - cursor0 >= 10,
                   "frames: moving the mouse over the desktop draws only the cursor",
                   "%d full frames, %d partial, %d cursor frames"
                   % (full1 - full0, partial1 - partial0, cursor1 - cursor0))
        self.same_as_full("cursor", "after the mouse moved")

    def clock(self):
        """The clock shows the new minute by itself."""
        width, height = (v // UI_SCALE for v in SCREEN_SIZE)
        area = (width - 100, height - 56, width - 18, height - 30)
        if time.monotonic() > self.clock_flip_at - 1.0:
            self.clock_flip_at += 60  # too late for this one: the next
        before = self.screendump("clock-before").logical_area(area)
        time.sleep(max(0.0, self.clock_flip_at - time.monotonic()))
        issue, seconds = self.watch_screen(
            "clock-after", lambda image: None
            if image.logical_area(area) != before else "the clock is the same", 10.0)
        self.check(issue is None, "frames: the clock shows the new minute by itself",
                   issue or "%.1f s after the minute" % seconds)

    def start_hover(self):
        """Start opens, lights what is under the mouse and closes, all in
        partial frames."""
        width, height = (v // UI_SCALE for v in SCREEN_SIZE)
        self.park()
        full0, partial0, _ = self.frame_counts()
        middle = (width // 2 - 200, 20, width // 2 + 200, height - DOCK_HEIGHT - 10)
        before = self.screendump("start-before", save=False).logical_area(middle)
        self.monitor.cmd("sendkey ctrl-esc")
        issue, _ = self.watch_screen("start", lambda im: None if pixels_changed(
            before, im.logical_area(middle)) > 20000 else "Start did not open", self.args.app_timeout)
        self.check(issue is None, "start: Ctrl+Esc opens it", issue or "start.png")
        for y in range(height // 2 + 20, height // 2 + 140, 30):
            self.pointer.move_to((width // 2 + 60, y))
        full1, partial1, _ = self.frame_counts()
        self.check(full1 == full0 and partial1 > partial0, "start: it draws only partial frames")
        self.same_as_full("start-hover", "with Start open")
        self.park()
        self.monitor.cmd("sendkey esc")
        issue, _ = self.watch_screen("start-closed", lambda im: None if im.logical_area(middle) == before
                                     else "Start is still open", self.args.app_timeout)
        self.check(issue is None, "start: Esc closes it", issue or "")

    def log_viewer(self):
        """The log shows new lines by itself, with no input meanwhile."""
        placed_re = re.compile(r"\[WM\] Placed " + Window.GEOMETRY)
        before = len(placed_re.findall(self.log_text()))
        self.launch_menu(PROGRAMS["Log"])
        placed = self.wait_for(lambda t: list(placed_re.finditer(t))[before:], self.args.app_timeout)
        if not placed:
            raise SmokeError("the log opened no window")
        window = Window.parse(placed[0])
        self.check_window_drawn("Log", window, "log-viewer")
        time.sleep(FRAMES_LOG_DELAY)
        first = self.screendump("log-viewer", save=False).logical_area(window.client())
        issue, seconds = self.watch_screen("log-viewer", lambda image: None
                                           if image.logical_area(window.client()) != first
                                           else "the log in the window is the same", 6.0)
        self.check(issue is None, "frames: the log shows new lines by itself",
                   issue or "%.1f s, no input" % seconds)
        self.click_at(window.close_button())

    def terminal_frames(self):
        """Typing into the Terminal draws only what changed, every letter in
        its own cell."""
        pid, window = self.open_program("Terminal")
        self.park()
        full0, partial0, _ = self.frame_counts()
        self.type_text("WiWiWiWiWi")
        issue, _ = self.watch_screen("console-grid", lambda image: None if any(
            window.inked_cells(image, row, range(3, 20)) == list(range(3, 13)) for row in range(6))
            else "ten letters do not fill ten cells", WINDOW_TIMEOUT)
        self.check(issue is None, "console: 10 wide and narrow letters fill exactly 10 cells",
                   issue or "console-grid.png")
        self.type_text("\nhelp\n")
        full1, partial1, _ = self.frame_counts()
        self.check(full1 == full0 and partial1 > partial0,
                   "frames: typing into the Terminal draws only partial frames",
                   "%d full, %d partial frames" % (full1 - full0, partial1 - partial0))
        self.same_as_full("typing", "after typing")
        since = len(self.log_text())
        self.monitor.cmd("sendkey esc")
        self.ended(pid, "Terminal: Esc closes it", since)

    def drag_title_bar(self, window, point):
        """Drag the window by its bar until the mouse is at point; the window
        the kernel logs when the button is released there."""
        def drag():
            self.pointer.move_to(window.title_bar())
            self.pointer.press()
            self.pointer.move_to(point)
            time.sleep(0.3)
            self.pointer.release()
        return self.logged_frame("Dropped", drag)

    def windows(self):
        """Windows stay above the dock (kernel/gui/wm)."""
        area = self.work_area()
        first_pid, first = self.open_program("Terminal")
        second_pid, second = self.open_program("Terminal")
        self.check(second.x == first.x + 24 and second.y == first.y + 24,
                   "windows: a second window moves off the first one's corner",
                   "%s, then %s" % (first, second))
        height = SCREEN_SIZE[1] // UI_SCALE
        dropped = self.drag_title_bar(second, (second.title_bar()[0], height - 20))
        self.check(dropped is not None and dropped.y > second.y and dropped.y + 40 <= area.h + 1,
                   "windows: dragged onto the dock, the bar stays above it", "dropped %s" % dropped)
        if dropped is not None:
            dropped = self.drag_title_bar(dropped, (dropped.title_bar()[0], 0))
            self.check(dropped is not None and dropped.y == area.y,
                       "windows: a drag to the top of the screen ends there", "dropped %s" % dropped)
        for pid in (second_pid, first_pid):  # the focused one closes first
            self.monitor.cmd("sendkey esc")
            self.ended(pid, "windows: Esc closes the window in front")
        placed = [Window.parse(m) for m in re.finditer(r"\[WM\] Placed " + Window.GEOMETRY, self.log_text())]
        outside = [str(w) for w in placed if not w.inside(area)]
        self.check(bool(placed) and not outside, "windows: every window placed inside the work area",
                   "outside: %s" % ", ".join(outside[:3]) if outside else "%d windows" % len(placed))

    def work_area(self):
        match = re.search(r"\[WM\] Work area " + Window.GEOMETRY, self.log_text())
        if not match:
            raise SmokeError("no [WM] Work area line in the log")
        return Window.parse(match)

    def logged_frame(self, what, action):
        """action() makes the window manager log "[WM] <what> x= y= w= h=";
        that frame, None if it logs none."""
        frame_re = re.compile(r"\[WM\] %s " % what + Window.GEOMETRY)
        before = len(frame_re.findall(self.log_text()))
        action()
        found = self.wait_for(lambda t: list(frame_re.finditer(t))[before:], 5.0)
        return Window.parse(found[0]) if found else None

    def resize_drag(self, start, end):
        """Drag from an edge or corner at start to end: the frame the
        window manager logs when the button is released there."""
        def drag():
            self.pointer.move_to(start)
            self.pointer.press()
            self.pointer.move_to(end)
            time.sleep(0.3)
            self.pointer.release()
        return self.logged_frame("Resized", drag)

    def cursor_pixel(self, point, expected):
        """The pixel under the pointer at point once it is the one expected,
        or when WINDOW_TIMEOUT has passed: black for the arrow (its tip is
        the border), white for the double arrows (their middle)."""
        self.pointer.move_to(point)
        deadline = time.monotonic() + WINDOW_TIMEOUT
        while True:
            found = self.screendump("cursor", save=False).logical_rgb(point)
            if found == expected or time.monotonic() > deadline:
                return found
            time.sleep(0.2)

    def window_resize(self):
        """Edges and corners resize, maximize fills the work area and gives
        the old frame back, and programs lay themselves out again, all in
        partial frames."""
        area = self.work_area()
        full0, _, _ = self.frame_counts()
        pid, terminal = self.open_program("Terminal")
        arrow = self.cursor_pixel(terminal.title_bar(), (0, 0, 0))
        double = self.cursor_pixel(terminal.bottom_right(), (255, 255, 255))
        self.check(arrow == (0, 0, 0) and double == (255, 255, 255),
                   "resize: the pointer is a double arrow over a corner",
                   "#%02x%02x%02x on the bar, #%02x%02x%02x on the corner" % (arrow + double))
        corner = terminal.bottom_right()
        smaller = self.resize_drag(corner, (corner[0] - 100, corner[1] - 30))
        self.check(str(smaller) == str(Window(terminal.x, terminal.y, terminal.w - 100, terminal.h - 30)),
                   "resize: dragging the Terminal's corner resizes it", str(smaller))
        if smaller is None:
            raise SmokeError("resize: the Terminal was not resized")
        narrow = self.resize_drag(smaller.left_edge(), (smaller.x + 400, smaller.left_edge()[1]))
        self.check(narrow is not None and narrow.w < smaller.w and narrow.w >= 320 and
                   narrow.x + narrow.w == smaller.x + smaller.w,
                   "resize: the left edge stops at the smallest width", str(narrow))
        if narrow is None:
            raise SmokeError("resize: the left edge did not resize")
        tall = self.resize_drag(narrow.top_edge(), (narrow.top_edge()[0], 0))
        self.check(tall is not None and tall.y == area.y and tall.y + tall.h == narrow.y + narrow.h,
                   "resize: the top edge stops at the work area", str(tall))
        self.park()
        self.same_as_full("resize-terminal", "after resizing")
        maximized = self.logged_frame("Maximized", self.clicking(tall.maximize_button()))
        self.check(str(maximized) == str(area), "resize: the maximize button fills the work area", str(maximized))
        restored = maximized and self.logged_frame("Restored", self.clicking(maximized.maximize_button()))
        self.check(str(restored) == str(tall), "resize: the button again gives back the old frame", str(restored))
        self.monitor.cmd("sendkey esc")
        self.ended(pid, "resize: Esc closes the Terminal")

        pid, editor = self.open_program("Editor")
        self.type_text("abcdefghij" * 7 + "\n" + "klmno pqrst " * 8)
        edge = editor.right_edge()
        narrow = self.resize_drag(edge, (edge[0] - 90, edge[1]))
        self.check(narrow is not None and narrow.w == editor.w - 90, "resize: the editor gets narrower", str(narrow))
        self.park()
        self.same_as_full("resize-editor", "a narrower editor")
        maximized = self.logged_frame("Maximized", self.clicking((narrow or editor).maximize_button()))
        self.check(str(maximized) == str(area), "resize: the editor fills the work area", str(maximized))
        self.park()
        self.same_as_full("resize-editor-maximized", "the whole editor")
        since = len(self.log_text())
        self.monitor.cmd("sendkey esc")
        self.sheet("Question", since)
        self.monitor.cmd("sendkey n")
        self.ended(pid, "resize: the editor closes without saving", since)

        if "[GemFS] Mounted" in self.log_text():
            files = self.open_explorer()
            edge = files.right_edge()
            wider = self.resize_drag(edge, (edge[0] + 60, edge[1]))
            self.check(wider is not None and wider.w == files.w + 60, "resize: Files gets wider", str(wider))
            self.park()
            self.same_as_full("resize-files", "wider Files")
            self.click_at((wider or files).close_button())
        full1, _, _ = self.frame_counts()
        references = 4 if "[GemFS] Mounted" in self.log_text() else 3
        self.check(full1 == full0 + references, "frames: resizing and maximizing draw only partial frames",
                   "%d full frames, %d of them references" % (full1 - full0, references))

    def sheet(self, kind, since):
        """Wait for a question of the system: "Question", "Open", "Save as"."""
        found = self.wait_for(lambda t: re.search(r"\[SHEET\] %s " % kind + Window.GEOMETRY, t[since:]),
                              self.args.app_timeout)
        if not self.check(bool(found), "sheet: %s" % kind):
            raise SmokeError("no sheet: " + kind)
        time.sleep(0.3)
        return Window.parse(found)

    # -- Files -----------------------------------------------------------------
    def dock_point(self, pin):
        """The middle of a pinned program: 0 is the gem, 1 Files. Only pinned
        programs may run."""
        width, height = (v // UI_SCALE for v in SCREEN_SIZE)
        pins = 9 if "[PKG] Installed rich-text" in self.log_text() else 8
        return (width // 2 + 48 * pin - 24 * (pins - 1), height - 33)

    def window_focus(self):
        """A minimized window takes no clicks, the next one gets the keys,
        and the dock brings it back, all in partial frames."""
        full0, partial0, _ = self.frame_counts(wait=False)
        explorer = self.open_explorer()
        pid, terminal = self.open_program("Terminal")
        self.click_at(self.dock_point(1))
        self.check_window_drawn("focus: Files brought to the front by the dock", explorer, "focus-files")
        self.logged_minimize(explorer)
        since = len(self.log_text())
        before = self.screendump("focus-before", save=False).logical_area(terminal.client())
        self.type_text("help\n")
        issue, _ = self.watch_screen("focus-terminal", lambda im: None
                                     if im.logical_area(terminal.client()) != before
                                     else "the Terminal did not get the keys", self.args.app_timeout)
        self.check(issue is None, "focus: after minimizing Files the Terminal gets the keys", issue or "")
        self.monitor.cmd("sendkey esc")
        self.ended(pid, "focus: Esc closes the focused Terminal", since)
        since = len(self.log_text())
        self.click_at(explorer.close_button())  # nothing is there now
        self.click_at(self.dock_point(1))
        self.check_window_drawn("focus: Files back from the dock", explorer, "focus-restored")
        self.check("[WM] Close Window" not in self.log_text()[since:],
                   "focus: a click where a hidden window was leaves it alone")
        full1, partial1, _ = self.frame_counts()
        self.check(full1 == full0 and partial1 > partial0,
                   "frames: opening, focusing, minimizing and closing draw only partial frames",
                   "%d full, %d partial frames" % (full1 - full0, partial1 - partial0))
        self.park()
        self.same_as_full("clicks", "after the clicks")
        self.click_at(explorer.close_button())

    def logged_minimize(self, window):
        since = len(self.log_text())
        self.click_at(window.minimize_button())
        self.check(bool(self.wait_for(lambda t: "[WM] Minimize" in t[since:], 5.0)),
                   "windows: the minimize button hides the window")
        self.park()

    def wait_explorer_path(self, path, since=0):
        opened = re.compile(r"\[EXPLORER\] Opened (.*)\r?\n")

        def listed(text):
            paths = opened.findall(text[since:])
            return paths and paths[-1].rstrip("\r") == path
        if not self.wait_for(listed, self.args.app_timeout):
            raise SmokeError("Files did not list " + path)

    def explorer_place(self, window, place, path):
        """Home is place 0, System 1."""
        since = len(self.log_text())
        self.click_at((window.x + 60, window.y + 27 + 31 * place))
        self.wait_explorer_path(path, since)
        time.sleep(0.4)

    def open_explorer(self, root=False):
        _, window = self.open_program("Files")
        self.wait_explorer_path(EXPLORER_HOME)
        if root:
            self.explorer_place(window, 1, "/")
        return window

    def file_explorer(self):
        """Select a row and start programs from the disk."""
        if "[GemFS] Mounted" not in self.log_text():
            print("SKIP  explorer: no file system, no programs to start", flush=True)
            return
        self.window_focus()
        explorer = self.open_explorer(root=True)
        about = explorer_entry(explorer, EXPLORER_ABOUT)
        row = (about[0] + 60, about[1] - 12, about[0] + 90, about[1] + 12)
        before = self.screendump("explorer-rows", save=False).logical_area(row)
        self.click_at(about)
        self.park()
        issue, _ = self.watch_screen("explorer-selected", lambda im: None
                                     if pixels_changed(before, im.logical_area(row)) > 300
                                     else "the row is not lit", WINDOW_TIMEOUT)
        self.check(issue is None, "explorer: a click selects a row", issue or "explorer-selected.png")

        def start():
            self.pointer.move_to(about)
            self.pointer.double_click()
        pid, window = self.opened_by(start, "About")
        first = self.screendump("about-updating", save=False).logical_area(window.client())
        issue, seconds = self.watch_screen("about-updating", lambda im: None
                                           if im.logical_area(window.client()) != first
                                           else "unchanged without input", 5.0)
        self.check(issue is None, "ABOUT.ELF: window redraws by itself", issue or "%.1f s" % seconds)
        self.monitor.cmd("sendkey esc")
        self.ended(pid, "ABOUT.ELF: Esc closes it")

        spawn_re = re.compile(r"\[PROC\] Spawned PID=(\d+) /USRSMOKE\.ELF")
        self.pointer.move_to(explorer_entry(explorer, EXPLORER_USRSMOKE))
        self.pointer.double_click()
        pids = self.wait_for(spawn_re.findall, self.args.app_timeout)
        reaped = pids and self.wait_for(lambda t: re.search(
            r"\[PROC\] Reaped PID=%s exit=(-?\d+)" % pids[0], t), self.args.app_timeout)
        self.check(bool(reaped) and reaped.group(1) == "42",
                   "explorer: /USRSMOKE.ELF, a program without a window, runs and exits")

    # -- stress test -----------------------------------------------------------
    def burst(self, keys):
        """Input while programs start or exit: small mouse moves and keys."""
        for key in keys:
            self.monitor.cmd("mouse_move 3 2")
            self.monitor.cmd("sendkey %s" % key)
            self.monitor.cmd("mouse_move -3 -2")
            time.sleep(0.03)

    def stress(self):
        cycles, start = self.args.stress, time.monotonic()
        typing = {"Terminal": "help\npid\nticks\nabc\n", "Files": "", "Editor": "hello gem\nxyz\n"}
        for cycle in range(cycles):
            if time.monotonic() > self.deadline:
                raise SmokeError("stress: time budget used up after %d cycles" % cycle)
            running = []
            for name, text in typing.items():
                before = len(re.findall(self.OPENED, self.log_text()))
                self.launch_menu(PROGRAMS[name])
                self.burst(["shift", "ctrl"])  # while the program starts
                opened = self.wait_for(lambda t: list(re.finditer(self.OPENED, t))[before:], self.args.app_timeout)
                if not opened:
                    raise SmokeError("stress: %s did not open a window" % name)
                running.append((name, opened[0].group(1), Window.parse(opened[0])))
                for key in key_names(text):
                    self.monitor.cmd("sendkey %s" % key)
                    time.sleep(0.02)
            for point in STRESS_WIGGLE:
                self.pointer.move_to(point)
            # close from the top window down, alternating Esc and the button
            for name, pid, window in reversed(running):
                since = len(self.log_text())
                if cycle % 2 == 0 and name != "Files":
                    self.monitor.cmd("sendkey esc")
                else:
                    self.pointer.home()
                    self.click_at(window.close_button())
                if name == "Editor":  # it asks about the text typed into it
                    self.wait_for(lambda t: "[SHEET] Question" in t[since:], self.args.app_timeout)
                    self.monitor.cmd("sendkey n")
                self.burst(["shift", "ctrl"])
                if not self.wait_for(lambda t, p=pid: "[PROC] Reaped PID=%s " % p in t, self.args.app_timeout):
                    raise SmokeError("stress: cycle %d, %s (PID=%s) was not reaped" % (cycle + 1, name, pid))
            print("  cycle %d/%d done (%.0f s)" % (cycle + 1, cycles, time.monotonic() - start), flush=True)
        text = self.log_text()
        pids = re.findall(r"\[PROC\] Spawned PID=(\d+) ", text)
        reaped = dict(re.findall(r"\[PROC\] Reaped PID=(\d+) exit=(-?\d+)", text))
        self.check(len(pids) == 3 * cycles and sorted(m[0] for m in re.findall(self.OPENED, text)) == sorted(pids),
                   "stress: %d programs started and opened their windows" % (3 * cycles), "%d" % len(pids))
        bad = ["%s:%s" % (p, reaped.get(p)) for p in pids if reaped.get(p) != "0"]
        self.check(not bad, "stress: every program ended with exit=0", ", ".join(bad[:5]))
        self.park()
        time.sleep(1.0)
        issue, _ = self.watch_screen("stress-end", lambda im: next(
            ("a window is still open at %s" % w for _, _, w in running if window_problem(im, w) is None), None), 5.0)
        self.check(issue is None, "stress: desktop empty at the end", issue or "stress-end.png")
        self.check(True, "stress: %d cycles" % cycles, "%.0f s" % (time.monotonic() - start))

    # -- text editor -----------------------------------------------------------
    def type_text(self, text):
        for name in key_names(text):
            if "alt_r" in name:
                self.monitor.cmd("sendkey %s 50" % name)
                time.sleep(0.13)
            else:
                # Release each key before sending the next one, including repeated keys.
                self.monitor.cmd("sendkey %s 20" % name)
                time.sleep(0.055)

    def keys(self, *names):
        for name in names:
            self.monitor.cmd("sendkey %s 20" % name)
            time.sleep(0.1)

    def editor_running(self, pid, what):
        time.sleep(1.0)
        return self.check("[PROC] Reaped PID=%s " % pid not in self.log_text(), "editor: %s" % what)

    def editor(self):
        start = time.monotonic()

        # a new document: Esc and the close button ask before closing
        pid, window = self.open_program("Editor")
        self.type_text("first line\nsecond")
        since = len(self.log_text())
        self.keys("esc")
        question = self.sheet("Question", since)
        self.check(question.inside(window) or question.w > window.w, "editor: the question lies over its window",
                   str(question))
        self.editor_running(pid, "the window stays while it asks")
        self.keys("esc")
        self.editor_running(pid, "Esc in the question cancels it")
        since = len(self.log_text())
        self.click_at(window.close_button())
        self.sheet("Question", since)

        # save it; there is no file yet, so the name comes first
        self.keys("y")
        self.sheet("Save as", since)
        self.type_text("notes\n")
        self.ended(pid, "editor: saved as \"notes\" and closed", since)

        # Files opens the file in the editor
        files = self.open_explorer()

        def open_note():
            self.pointer.move_to(explorer_entry(files, EDITOR_NOTE_ROW))
            self.pointer.double_click()
        pid, window = self.opened_by(open_note, "Editor from Files")
        self.check("[UTEXTEDIT] Spawned PID=%s for %s" % (pid, EDITOR_FILE) in self.log_text(),
                   "editor: Files passed %s" % EDITOR_FILE)
        self.keys("end")
        self.type_text(" +more")
        self.keys("ctrl-s")
        time.sleep(1.0)
        since = len(self.log_text())
        self.keys("esc")
        self.ended(pid, "editor: after Ctrl+S, Esc closes without asking", since)
        self.click_at(files.close_button())

        # a program cannot be saved over
        pid, window = self.open_program("Editor")
        self.type_text("x")
        since = len(self.log_text())
        self.keys("ctrl-shift-s")
        self.sheet("Save as", since)
        self.keys("ctrl-a")
        self.type_text("UTERM.ELF\n")
        self.wait_for(lambda t: "[SHEET] Answer 1" in t[since:], 5.0)
        self.editor_running(pid, "a name of a program keeps the document open")
        since = len(self.log_text())
        self.keys("esc")
        found = self.wait_for(lambda t: "[SHEET] Question" in t[since:] or "Reaped PID=%s " % pid in t[since:], 5.0)
        self.keys("n")
        self.ended(pid, "editor: then it closes", since)
        self.editor_features()
        self.check(bool(found), "editor: done", "%.0f s" % (time.monotonic() - start))

    def editor_features(self):
        """Selection, clipboard, undo, find and the mouse, then a file of
        about 100 KB; check_editor_files reads both files on the host."""
        pid, window = self.open_program("Editor")
        self.type_text("alpha beta gamma\nsecond line")
        self.keys("ctrl-a", "ctrl-c", "ctrl-end", "ret", "ctrl-v")  # everything twice
        self.type_text("XYZ")
        self.keys("ctrl-z", "ctrl-y", "ctrl-z", "ctrl-f")
        self.type_text("beta")
        self.keys("ret")                 # found and chosen
        self.type_text("BETA")
        self.keys("ctrl-g", "delete")    # the next one
        # the mouse: the second row, from its start to the gap after "second"
        x, y = window.x + 1 + 22, window.y + 1 + 44 + 34 + 11
        area = (x, y - 9, x + 30, y + 9)
        self.park()
        time.sleep(0.5)
        before = self.screendump("editor-drag", save=False).logical_area(area)
        self.pointer.move_to((x + 1, y))
        self.pointer.press()
        self.pointer.move_to((x + 46, y))
        self.pointer.release()
        self.park()
        issue, _ = self.watch_screen("editor-drag", lambda im: None if pixels_changed(
            before, im.logical_area(area)) > 200 else "nothing is selected", WINDOW_TIMEOUT)
        self.check(issue is None, "editor: a mouse drag selects text", issue or "editor-drag.png")
        self.type_text("2nd")
        since = len(self.log_text())
        self.keys("ctrl-s")
        self.sheet("Save as", since)
        self.type_text("features\n")
        self.wait_for(lambda t: "[SHEET] Answer 1" in t[since:], 5.0)
        time.sleep(1.0)
        since = len(self.log_text())
        self.keys("esc")
        self.ended(pid, "editor: the saved document closes without asking", since)

        # a large file, opened from Files in System
        files = self.open_explorer(root=True)

        def open_big():
            self.pointer.move_to(explorer_entry(files, 1))
            self.pointer.double_click()
        pid, window = self.opened_by(open_big, "Editor with a large file")
        self.check("for %s" % EDITOR_BIG_FILE in self.log_text(), "editor: the large file is open")
        self.keys("ctrl-end")
        self.type_text("END")
        self.keys("ctrl-s")
        time.sleep(1.5)
        since = len(self.log_text())
        self.keys("esc")
        self.ended(pid, "editor: the large file is saved", since)
        self.click_at(files.close_button())

    def check_editor_files(self):
        """What the editor test left on the disk, read on the host."""
        uterm = os.path.join(os.path.dirname(self.args.image), "uterm_image.bin")
        with open(uterm, "rb") as f:
            program = f.read()
        for path, saved in [(EDITOR_FILE, EDITOR_SAVED), ("/UTERM.ELF", program),
                            (EDITOR_FEATURES_FILE, EDITOR_FEATURES_SAVED),
                            (EDITOR_BIG_FILE, EDITOR_BIG_TEXT + b"END")]:
            result = mkgemfs("cat", self.disks["data"], path)
            self.check(result.returncode == 0 and result.stdout == saved,
                       "disk: %s holds what it should" % path,
                       "%d bytes, ends %r" % (len(result.stdout), result.stdout[-40:]))

    def explorer_scroll(self):
        """Browse a full folder with the keyboard and the scrollbar."""
        window = self.open_explorer()
        since = len(self.log_text())
        self.pointer.move_to(explorer_entry(window, 0))
        self.pointer.double_click()
        self.wait_explorer_path(EXPLORER_DIR, since)
        self.park()
        time.sleep(0.6)
        rows = explorer_rows(window)
        names = (window.x + 190, window.y + 46, window.x + window.w - 90, window.y + 44 + 32 * rows)
        first = self.screendump("explorer-folder").logical_area(names)

        def moved(key, same, what):
            self.keys(key)
            issue, _ = self.watch_screen("explorer-" + key, lambda im: None
                                         if (im.logical_area(names) == first) == same
                                         else "the list did not follow", self.args.app_timeout)
            self.check(issue is None, "explorer: " + what, issue or "")
        moved("pgdn", False, "Page Down advances the list")
        moved("home", True, "Home returns to the first row")
        self.pointer.move_to((window.x + window.w - 14, window.y + 54))
        self.pointer.press()
        self.pointer.move_to((window.x + window.w - 14, window.y + 44 + 32 * rows - 2))
        time.sleep(0.2)
        self.pointer.release()
        time.sleep(1.0)

        def open_last():
            self.pointer.move_to(explorer_entry(window, rows - 1))
            self.pointer.double_click()
        pid, _ = self.opened_by(open_last, "Editor from the last row")
        self.check("[UTEXTEDIT] Spawned PID=%s for %s" % (pid, EXPLORER_LAST_FILE) in self.log_text(),
                   "explorer: dragging the bar reaches the last of 110 files")
        since = len(self.log_text())
        self.keys("esc")
        self.ended(pid, "explorer: the last file closes", since)

    # -- Files: names, copies, deleting ------------------------------------------
    def explorer_context(self, point, items, row, what):
        """Right click, then the item at row of the menu."""
        since = len(self.log_text())
        self.click_at(point, 2)
        match = self.wait_for(lambda t: re.search(r"\[MENU\] Context " + Window.GEOMETRY, t[since:]),
                              self.args.app_timeout)
        if not match:
            raise SmokeError("right click did not open the system menu")
        menu = Window.parse(match)
        if not self.check(menu.inside(self.work_area()) and menu.h == 12 + 28 * items,
                          "explorer: the menu (%s) fits and has %d items" % (what, items), str(menu)):
            raise SmokeError("context menu geometry is wrong")
        time.sleep(0.3)
        self.click_at((menu.x + 40, menu.y + 20 + 28 * row))
        time.sleep(0.5)

    def explorer_error(self, window, shot, what, error=True):
        """A red note at the bottom of the window, or none."""
        note = (window.x + 160, window.y + window.h - 39, window.x + window.w - 12, window.y + window.h - 9)
        issue, _ = self.watch_screen(shot, lambda im: None
                                     if (reddish_pixels(im.logical_area(note)) > 20) == error
                                     else "no note" if error else "the note is still there", self.args.app_timeout)
        self.check(issue is None, "explorer: " + what, issue or shot + ".png")

    def explorer_logged(self, what, path, timeout=None):
        line = re.compile(r"\[EXPLORER\] %s %s\r?\n" % (what, re.escape(path)))
        return self.wait_for(line.search, self.args.app_timeout if timeout is None else timeout)

    def explorer_folder(self, window, row, path):
        since = len(self.log_text())
        self.click_at(explorer_entry(window, row))
        self.keys("ret")
        self.wait_explorer_path(path, since)
        time.sleep(0.4)

    def named(self, action, what):
        since = len(self.log_text())
        action()
        self.check(bool(self.wait_for(lambda t: re.search(r"\[EXPLORER\] (Named|Created)", t[since:]),
                                      self.args.app_timeout)), "explorer: " + what)
        time.sleep(0.6)

    def explorer_names(self):
        window = self.open_explorer()  # Home holds only Work
        blank = explorer_entry(window, 6)
        self.explorer_context(blank, 2, 0, "nothing under the mouse")
        self.type_text("cancelled")
        self.keys("esc")
        self.explorer_context(blank, 2, 0, "after Esc")
        self.keys("ctrl-a", "backspace", "ret")
        self.explorer_error(window, "empty-name", "an empty name is refused")
        self.type_text("bad/name\n")
        self.explorer_error(window, "invalid-name", "a slash is refused")
        self.keys("ctrl-a")
        self.type_text("w" * 54 + "ą\n")
        self.explorer_error(window, "long-name", "56 UTF-8 bytes are refused")
        self.keys("ctrl-a")
        self.type_text("Work\n")
        self.explorer_error(window, "taken-name", "a taken name is refused")
        self.keys("ctrl-a")
        self.named(lambda: self.type_text("New Notes\n"), "a folder is created")
        self.explorer_error(window, "created-folder", "the note is gone", error=False)

        self.explorer_context(explorer_entry(window, 0), 4, 1, "a folder")
        self.keys("ctrl-a")
        self.named(lambda: self.type_text(RENAME_FOLDER + "\n"), "the folder has a new name")
        self.explorer_folder(window, 0, RENAME_DIR)
        self.explorer_context(explorer_entry(window, 0), 4, 1, "a file")
        self.keys("ctrl-a")
        self.type_text("taken.txt\n")
        self.explorer_error(window, "rename-collision", "a rename cannot replace another file")
        self.keys("ctrl-a")
        self.named(lambda: self.type_text("final notes.txt\n"), "the file has a new name")

        # in My Work: final notes.txt (row 0), taken.txt (row 1)
        self.click_at(explorer_entry(window, 0))
        self.keys("ctrl-c", "ctrl-v")
        copy = RENAME_DIR + "/final notes kopia.txt"
        self.check(bool(self.explorer_logged("Pasted", copy)), "explorer: Ctrl+C, Ctrl+V pastes a copy")
        time.sleep(0.6)
        self.click_at(explorer_entry(window, 2))
        since = len(self.log_text())
        self.keys("delete")
        self.sheet("Question", since)
        self.keys("esc")
        self.check(not self.explorer_logged("Deleted", copy, timeout=0.75), "explorer: Esc keeps the file")
        since = len(self.log_text())
        self.keys("delete")
        self.sheet("Question", since)
        self.keys("ret")
        self.check(bool(self.explorer_logged("Deleted", copy)), "explorer: Enter deletes the file")

        # Home: My Work (row 0), New Notes (row 1)
        self.explorer_place(window, 0, EXPLORER_HOME)
        self.explorer_context(explorer_entry(window, 0), 4, 2, "copy a folder")
        self.explorer_context(blank, 3, 2, "paste")
        folder = EXPLORER_HOME + "/My Work kopia"
        self.check(bool(self.explorer_logged("Pasted", folder)), "explorer: the menu pastes a copy of the folder")
        time.sleep(0.6)
        since = len(self.log_text())
        self.explorer_context(explorer_entry(window, 2), 4, 3, "delete a folder")
        self.sheet("Question", since)
        self.keys("ret")
        self.check(bool(self.explorer_logged("Deleted", folder)), "explorer: the folder and its files are gone")

        time.sleep(0.6)
        self.explorer_context(blank, 3, 1, "a new text")
        pid, _ = self.opened_by(lambda: self.keys("ret"), "Editor with a new text")
        self.check("[UTEXTEDIT] Spawned PID=%s for %s" % (pid, NEW_TEXT_FILE) in self.log_text(),
                   "explorer: the new text opens in the editor")
        since = len(self.log_text())
        self.keys("esc")  # nothing typed: the editor just closes
        self.ended(pid, "explorer: the editor of the new text closes", since)

    def explorer_names_reboot(self):
        self.check("[PROC] Programs on GemFS: 0 seeded, 4 up to date" in self.log_text(),
                   "explorer: reboot kept the built-in programs")
        window = self.open_explorer()
        self.explorer_folder(window, 0, RENAME_DIR)
        start_re = re.compile(r"\[UTEXTEDIT\] Spawned PID=\d+ for " + re.escape(RENAME_FILE))
        self.click_at(explorer_entry(window, 0))
        time.sleep(1.0)
        self.click_at(explorer_entry(window, 0))
        self.check(not self.wait_for(start_re.search, 0.75), "explorer: two separate clicks only select the file")
        time.sleep(1.0)

        def open_file():
            self.pointer.double_click()
        pid, _ = self.opened_by(open_file, "Editor with the renamed file")
        self.check(bool(start_re.search(self.log_text())), "explorer: the editor gets the renamed path")
        since = len(self.log_text())
        self.keys("esc")
        self.ended(pid, "explorer: the renamed file closes", since)

    def check_explorer_names(self):
        disk = self.disks["data"]
        root = {"Home/", "ABOUT.ELF", "UTERM.ELF", "USRSMOKE.ELF", "UTEXTEDIT.ELF"}
        if "[BOOTLOG] Saved /Boot log.txt" in self.log_text():
            root.add("Boot log.txt")
        for path, entries in [("/", root),
                              (EXPLORER_HOME, {"My Work/", "New Notes/", "Nowy tekst.txt"}),
                              (RENAME_DIR, {"final notes.txt", "taken.txt"}),
                              (EXPLORER_HOME + "/New Notes", set())]:
            result = mkgemfs("ls", disk, path)
            names = {line.split(maxsplit=3)[3]
                     for line in result.stdout.decode().splitlines() if line}
            self.check(result.returncode == 0 and names == entries,
                       "disk: expected names in " + path, ", ".join(sorted(names)))
        for path, saved in [(RENAME_FILE, RENAME_FILES["draft.txt"]),
                            (RENAME_DIR + "/taken.txt", RENAME_FILES["taken.txt"]),
                            (NEW_TEXT_FILE, b"")]:
            result = mkgemfs("cat", disk, path)
            self.check(result.returncode == 0 and result.stdout == saved,
                       "disk: content preserved in " + path)


    # -- self-test -------------------------------------------------------------
    def selftest(self, boot):
        """One boot of the self-test image. Check names of the second boot
        say so; the first boot writes files that the second one checks."""
        label = "selftest" if boot == 1 else "selftest (second boot)"
        start = time.monotonic()
        result_re = re.compile(r"^\[SELFTEST\] RESULT: (PASS|FAIL) \("
                               r"(?:\d+ of )?(\d+) checks(?:, (\d+) skipped)?"
                               r"\)$", re.M)
        panic_re = re.compile(r"^\[PANIC\][^\n]*(?=\n)", re.M)  # whole line

        def finished(text):
            # a panic before the result stops the kernel: no need to wait
            text = text.replace("\r", "")
            return result_re.search(text) or panic_re.search(text)

        result = self.wait_for(finished, SELFTEST_TIMEOUT)
        if result and result.re is panic_re:
            self.check(False, label + ": finished",
                       "kernel panic before the result: %s" % result.group(0))
            return
        if not self.check(bool(result), label + ": finished",
                          "%.1f s" % (time.monotonic() - start)):
            return
        text = self.log_text().replace("\r", "")
        passed = re.findall(r"^\[SELFTEST\] PASS (.*)$", text, re.M)
        failed = re.findall(r"^\[SELFTEST\] FAIL (.*)$", text, re.M)
        skipped = re.findall(r"^\[SELFTEST\] SKIP (.*)$", text, re.M)
        total = int(result.group(2))
        self.check(result.group(1) == "PASS" and not failed and
                   len(passed) == total,
                   "%s: all %d checks passed" % (label, total),
                   "; ".join(failed[:3]) if failed else
                   "%d PASS lines" % len(passed))
        explorer_checks = {
            "explorer: GUI runs while a folder read waits for a write",
            "explorer: shows the current folder after the write",
            "explorer: a Rust panic ends only its process",
            "explorer: the desktop reopens and closes Explorer after a panic",
        }
        self.check(explorer_checks.issubset(passed),
                   label + ": Explorer concurrency and panic recovery checks passed")
        if boot == 1:
            self.check(any(line.startswith("fs: wrote " + PERSIST_NOTE)
                           for line in passed),
                       label + ": wrote a file for the second boot")
        else:
            survived = [line for line in passed
                        if line.startswith("fs: after a reboot")]
            self.check(len(survived) == 2,
                       label + ": the files of the first boot survived",
                       "; ".join(survived) or "no 'after a reboot' checks")
            self.check(re.search(r"^\[PROC\] Programs on GemFS: 0 seeded",
                                 text, re.M) is not None,
                       label + ": the programs were not written again")
            # failed, interrupted and killed writes gave their blocks back
            self.check("[GemFS] Nothing to reclaim" in text,
                       label + ": the first boot left nothing to reclaim")
        for line in skipped:
            print("SKIP  %s: %s" % (label, line), flush=True)

        # every fault test ended its program, and nothing else faulted
        faults = [line for line in passed if line.startswith("fault ")]
        user_faults = re.findall(r"^\[USERFAULT\] ", text, re.M)
        self.check(len(faults) > 0 and len(user_faults) == len(faults),
                   label + ": one [USERFAULT] per fault test",
                   "%d fault tests, %d [USERFAULT] lines"
                   % (len(faults), len(user_faults)))
        self.screendump("selftest" if boot == 1 else "selftest-boot2")

        overflow = self.wait_for(lambda t: SELFTEST_OVERFLOW in t,
                                 SELFTEST_PANIC_TIMEOUT)
        if not self.check(bool(overflow),
                          label + ": kernel stack overflow test started"):
            return
        text = self.log_text().replace("\r", "")
        before = text[:text.index(SELFTEST_OVERFLOW)]
        self.check("PANIC" not in before,
                   label + ": no panic before the overflow test")
        bad = interleaved_lines(before)
        self.check(not bad, label + ": no interleaved lines",
                   "; ".join(repr(line) for line in bad[:3]))

        panic = self.wait_for(
            lambda t: SELFTEST_DOUBLE_FAULT.search(t.replace("\r", "")),
            SELFTEST_PANIC_TIMEOUT)
        text = self.log_text()
        self.check(bool(panic) and text.count("[PANIC]") == 1,
                   label + ": the overflow ends in the double fault handler",
                   "guard page named, registers dumped" if panic else
                   "no double fault panic naming the guard page")
        self.check(self.qemu.poll() is None, "QEMU still running at the end")
        if panic:
            # kernel/ui/textcon.c: the panic on a red screen, in the VGA
            # BIOS font, for a machine without a serial cable
            shot = "panic" if boot == 1 else "panic-boot2"

            def problem(image):
                corner = image.rgb(SCREEN_SIZE[0] - 2, SCREEN_SIZE[1] - 2)
                if corner != PANIC_RGB:
                    return "corner pixel is #%02x%02x%02x" % corner
                top = image.logical_area((0, 0, 200, 16))
                if not has_color(top, (255, 255, 255)):
                    return "no text in the first line"
                return None

            issue, _ = self.watch_screen(shot, problem, WINDOW_TIMEOUT)
            self.check(issue is None, label + ": the panic is on the screen, "
                       "white on red", "%s.png%s" % (shot, ", " + issue
                                                    if issue else ""))

    def check_between_boots(self):
        """What the first self-test boot left on the GemFS disk, read on the
        host with tools/mkgemfs."""
        self.check_gemfs("after the first boot")
        for path, expected, what in (
                (PERSIST_NOTE, PERSIST_TEXT, "from the kernel"),
                (FILETEST_BIG, FILETEST_TABLE, "from FILETEST.ELF")):
            result = mkgemfs("cat", self.disks["data"], path)
            self.check(result.returncode == 0 and result.stdout == expected,
                       "disk: %s (%s) reads back on the host" % (path, what),
                       "%d bytes" % len(result.stdout) if result.returncode == 0
                       else result.stderr.decode(errors="replace").strip())

    def scan_log(self):
        text = self.log_text()
        hits = []
        for pattern in FAILURE_PATTERNS:
            for match in re.finditer(pattern, text):
                start = text.rfind("\n", 0, match.start()) + 1
                end = text.find("\n", match.end())
                hits.append(text[start:end if end >= 0 else None].strip())
        self.check(not hits, "serial log: no PANIC, faults or failures",
                   "; ".join(hits[:3]))
        bad = interleaved_lines(text)
        self.check(not bad, "serial log: no interleaved lines",
                   "; ".join(repr(line) for line in bad[:3]))
        if self.args.data_disk == "gemfs" and not self.args.no_data_disk and \
                "[GemFS] Setup mode" not in text:
            # the kernel walks the tree at mount; only --leftovers left
            # anything for it to free
            line = (LEFTOVERS_RECLAIMED if self.args.leftovers else
                    "[GemFS] Nothing to reclaim")
            self.check(line in text, "serial log: %s" % line)
        for pattern in self.args.expect_log:
            self.check(re.search(pattern, text) is not None,
                       "serial log: /%s/" % pattern)
        self.check(self.qemu.poll() is None, "QEMU still running at the end")

    def open_versions(self, what):
        """Open Version Manager from the Apps menu; it reads the CD and the
        floppy at once. Returns its "[VERSIONS] Packages: ..." line."""
        since = len(self.log_text())
        self.launch_menu(PROGRAMS["Versions"] if DESIGN == 2 else "versions", *VERSIONS_MENU)
        line = self.wait_for(
            lambda t: re.search(r"\[VERSIONS\] Packages: [^\n]*", t[since:]),
            self.args.app_timeout)
        opened = re.search(r"\[WINDOW\] Opened PID=\d+ handle=\d+ " +
                           Window.GEOMETRY, self.log_text()[since:])
        self.check(bool(line) and bool(opened),
                   "packages: Version Manager opens and reads the drives (%s)"
                   % what, line.group(0) if line else "no [VERSIONS] line")
        if opened:
            self.versions_window = Window.parse(opened)
            self.check_window_drawn("Version Manager", self.versions_window,
                                    "versions-%s" % what)
        return line.group(0) if line else ""

    def versions_key(self, key, expect, what):
        """Press a key in Version Manager and wait for a log line."""
        since = len(self.log_text())
        self.monitor.cmd("sendkey %s" % key)
        found = self.wait_for(lambda t: re.search(expect, t[since:]),
                              self.args.app_timeout)
        self.check(bool(found), what, found.group(0) if found else
                   "no line matching %s" % expect)
        return found

    def start_hello(self, what):
        since = len(self.log_text())
        self.launch_menu("hello")
        found = self.wait_for(
            lambda t: "[PKG] Started /Apps/hello/HELLO.ELF" in t[since:] and
            re.search(r"\[CONSOLE\] Opened PID=(\d+)", t[since:]),
            self.args.app_timeout)
        self.check(bool(found), "packages: Apps -> Hello starts "
                   "/Apps/hello/HELLO.ELF (%s)" % what)
        if found:
            self.monitor.cmd("sendkey esc")
            pid = found.group(1)
            self.wait_for(lambda t: "[PROC] Reaped PID=%s " % pid in t[since:],
                          self.args.app_timeout)

    def packages(self, boot):
        """Version Manager with the floppy of prepare_packages()."""
        if boot == 1:
            line = self.open_versions("first")
            text = self.log_text()
            self.check("Packages: 3, 3 to install" in line and
                       "[VERSIONS] USB: 1 package(s), 1 to install" in text and
                       "[VERSIONS] CD: 1 package(s), 1 to install" in text and
                       "[VERSIONS] Floppy: 1 package(s), 1 to install" in text,
                       "packages: one package to install on the USB stick (the "
                       "Mac's ._ file left out), the CD and the floppy each "
                       "(GemOS is newer)", line)
            self.check(re.search(r"\[USB\] Port 1: [^\n]*, \d+ MB", text),
                       "packages: the USB stick is found and ready")
            self.versions_key(
                "ret", r"\[PKG\] Installed GemOS %s: \d+ bytes of kernel"
                % re.escape(TEST_SYSTEM_VERSION),
                "packages: Enter installs GemOS %s into the boot area"
                % TEST_SYSTEM_VERSION)
            self.versions_key(
                "ret", r"\[PKG\] Installed hello 1\.0\.0 in /Apps/hello",
                "packages: Enter installs the next one, Hello 1.0.0")
            self.versions_key(
                "ret", r"\[VERSIONS\] Could not install BROKEN\.GPK",
                "packages: a damaged package (Hello 1.1.0) is refused")
            self.check("[PKG] Install failed: BROKEN.GPK: a file in the package "
                       "is damaged (checksum)" in self.log_text() or
                       "[PKG] Install failed: BROKEN.GPK: the package is "
                       "damaged (checksum)" in self.log_text(),
                       "packages: ... because its checksum does not match")
            self.start_hello("first boot")
            # back to Version Manager, then take the floppy out
            self.pointer.move_to(self.versions_window.title_bar())
            self.pointer.click()
            time.sleep(0.3)
            self.monitor.cmd("eject -f floppy0")
            self.monitor.cmd("eject -f ide1-cd0")
            self.monitor.cmd("device_del stickdev")
            time.sleep(0.5)
            since = len(self.log_text())
            self.versions_key(
                "r", r"\[VERSIONS\] Floppy: There is no floppy",
                "packages: R with an empty drive says there is no disk")
            self.check("[VERSIONS] CD: There is no CD" in
                       self.log_text()[since:] and
                       "[VERSIONS] USB: There is no USB stick" in
                       self.log_text()[since:],
                       "packages: ... and that the CD drive is empty and the "
                       "USB stick is out")
        else:
            text = self.log_text()
            self.check(re.search(r"\[BOOT\] GemOS %s\r?\n"
                                 % re.escape(TEST_SYSTEM_VERSION), text),
                       "packages: the next start runs the installed kernel",
                       "GemOS %s" % TEST_SYSTEM_VERSION)
            self.check(re.search(r"\[PKG\] Installed apps: 1\r?\n", text),
                       "packages: the installed app is found at boot")
            self.start_hello("after the restart")
            line = self.open_versions("second")
            self.check("Packages: 3, 1 to install" in line,
                       "packages: after the restart only the damaged one "
                       "is offered", line)

    def check_packages(self):
        """On the host, after both boots: what the installs wrote."""
        disk = self.disks["data"]
        self.check(disk_kernel(disk) == self.test_kernel,
                   "packages: the boot area holds the kernel of GEMOS.GPK")
        listing = mkgemfs("ls", disk, "/Apps/hello")
        names = listing.stdout.decode(errors="replace")
        self.check(listing.returncode == 0 and "s   " in names and
                   "HELLO.ELF" in names and "PACKAGE.INF" in names,
                   "packages: /Apps/hello holds HELLO.ELF and PACKAGE.INF as "
                   "system files", names.strip().replace("\n", "; "))
        program = mkgemfs("cat", disk, "/Apps/hello/HELLO.ELF")
        self.check(program.stdout == self.hello_program,
                   "packages: /Apps/hello/HELLO.ELF is the packed program")
        apps = mkgemfs("ls", disk, "/Apps").stdout.decode(errors="replace")
        self.check(".new" not in apps, "packages: no unfinished install left",
                   apps.strip().replace("\n", "; "))

    def shutdown(self):
        """GemOS -> Shutdown: the kernel lets a GemFS call in progress
        finish, keeps any other from starting and turns the machine off,
        so QEMU exits by itself. With --no-acpi the APM fallback may turn
        it off. If it halts, the screen says it is safe to turn it off."""
        since = len(self.log_text())
        if DESIGN == 2:
            self.keys("ctrl-esc")
            self.type_text(PROGRAMS["Shut down"])
            time.sleep(0.5)
        else:  # an older system: its button in Start, or its menu
            self.pointer.home()
            height = SCREEN_SIZE[1] // UI_SCALE
            self.click_at((26, height - 22) if DESIGN else (40, 13))
            time.sleep(0.4)
            self.pointer.move_to((370, height - 91) if DESIGN else (60, 65))
        start = time.monotonic()
        try:
            self.monitor.cmd("sendkey ret" if DESIGN == 2 else "mouse_button 1")
        except (OSError, SmokeError):
            pass  # QEMU has already turned off

        if self.args.no_acpi:
            def fallback(log):
                if self.qemu.poll() == 0 and "[POWER] Trying BIOS APM" in log[since:]:
                    return "APM powered off the VM"
                if "[POWER] Still running" in log[since:]:
                    return "kernel halted"
                if "[POWER] Trying BIOS APM" not in log[since:]:
                    return None
                # SeaBIOS may halt inside INT 15h when the power controller
                # cannot turn the machine off. The fallback screen was
                # drawn before firmware took control.
                try:
                    regs = self.monitor.cmd("info registers")
                except (OSError, SmokeError):
                    return None
                cr0 = re.search(rb"CR0=([0-9a-fA-F]+)", regs)
                if (b"HLT=1" in regs and b"CS =f000" in regs and cr0 and
                        not int(cr0.group(1), 16) & 1):
                    return "BIOS halted in real mode"
                return None

            result = self.wait_for(fallback, 30.0)
            self.check(bool(result), "shutdown: without ACPI, used APM or halted",
                       result or "no power-off or halt detected")
            if result == "APM powered off the VM":
                return

            def problem(image):
                width, height = (v // UI_SCALE for v in SCREEN_SIZE)
                corner = image.logical_rgb((10, 10))
                middle = image.logical_area((width // 2 - 150, height // 2 - 60,
                                             width // 2 + 150, height // 2 + 60))
                white = sum(1 for i in range(0, len(middle), 3)
                            if min(middle[i:i + 3]) > 200)
                if DESIGN == 2 and not corner[1] > corner[0] + 20:
                    return "corner pixel #%02x%02x%02x" % corner
                if white < 200:
                    return "%d white pixels in the middle" % white
                return None

            issue, seconds = self.watch_screen("shutdown", problem,
                                               WINDOW_TIMEOUT)
            self.check(issue is None, "shutdown: the screen says it is safe "
                       "to turn the computer off",
                       "shutdown.png, %s" % (issue or "%.1f s" % seconds))
            return

        try:
            code = self.qemu.wait(timeout=30)
        except subprocess.TimeoutExpired:
            code = None
        self.check(code == 0, "shutdown: GemOS -> Shutdown turns the machine "
                   "off", "QEMU exited with status %s after %.1f s"
                   % (code, time.monotonic() - start) if code is not None
                   else "QEMU still running after 30 s")
        text = self.log_text()
        steps = ["[POWER] Shutdown requested", "[POWER] Powering off"]
        if "[GemFS] Mounted" in text:
            steps.insert(1, "[GemFS] Stopped")
        found = [text.find(step, since) for step in steps]
        failures = [p for p in FAILURE_PATTERNS + [r"\[POWER\] Still running"]
                    if re.search(p, text[since:])]
        self.check(min(found) >= 0 and found == sorted(found) and not failures,
                   "shutdown: the log shows %s, in that order"
                   % ", then ".join(steps),
                   "missing: %s" % ", ".join(s for s, f in zip(steps, found)
                                             if f < 0) if min(found) < 0
                   else "failures: %s" % ", ".join(failures) if failures
                   else "")

    def save_diagnostics(self):
        """On failure: the screen and the CPU registers (EIP shows where the
        guest is, e.g. `nm build/kernel.elf | sort`) next to the log."""
        try:
            self.screendump("failure")
            with open(os.path.join(self.out, "registers.txt"), "wb") as f:
                f.write(self.monitor.cmd("info registers"))
            print("diagnostics: failure.png, registers.txt", flush=True)
        except (OSError, SmokeError, ValueError):
            pass

    def run(self):
        self.prepare_disks()
        if self.args.editor:
            self.prepare_explorer_directory()
        if self.args.explorer:
            self.prepare_explorer_names()
        if self.args.preboot:
            self.preboot()
        if self.args.leftovers:
            self.crash_leftovers()
        self.snapshot_disks()
        boots = 2 if self.args.selftest or self.args.explorer or \
            self.args.packages or self.args.install or \
            self.args.upgrade_from else 1
        reboot_files = None
        for boot in range(1, boots + 1):
            if boot == 2:
                if self.args.install:
                    self.check_gemfs("after installing")
                elif self.args.packages or self.args.upgrade_from:
                    self.check_gemfs("before restarting")
                elif self.args.explorer:
                    self.check_gemfs("before restarting")
                    reboot_files = gemfs_content(self.disks["data"])
                else:
                    self.check_between_boots()
            if not self.run_once(boot):
                return
        self.check_disks()
        if self.args.packages:
            self.check_packages()
        if self.args.install:
            self.check_install()
        if self.args.upgrade_from:
            self.check_upgrade_files()
        if self.args.explorer:
            self.check_explorer_names()
            self.check(gemfs_content(self.disks["data"]) == reboot_files,
                       "disk: reboot and reopening the file left all other files unchanged")

    def run_once(self, boot):
        """One QEMU run of the test; False if it could not finish."""
        self.start_qemu("serial.log" if boot == 1 else "serial-boot2.log")
        try:
            if not self.boot():
                self.save_diagnostics()
                return False
            if not (self.args.install and boot == 1):
                self.desktop()  # GemOS Setup covers it at once
            old_system = self.args.upgrade_from and boot == 1
            if self.args.upgrade_from and boot == 2:
                self.check_upgraded()
            if not (self.args.selftest or self.args.stress or
                    self.args.editor or self.args.explorer or
                    self.args.packages or self.args.install or old_system):
                self.cursor_frames()
                self.clock()
                self.start_hover()
                self.log_viewer()
            if self.args.selftest:
                self.selftest(boot)
            elif self.args.stress:
                self.stress()
            elif self.args.editor:
                self.editor()
                self.explorer_scroll()
            elif self.args.explorer:
                if boot == 1:
                    self.explorer_names()
                else:
                    self.explorer_names_reboot()
            elif self.args.packages:
                self.packages(boot)
            elif self.args.install:
                self.install(boot)
            elif old_system:
                self.upgrade()
            else:
                self.terminal_frames()
                self.windows()
                self.window_resize()
                self.file_explorer()
            if not self.args.selftest and not (self.args.install and boot == 1):
                self.scan_log()
                self.shutdown()
            if any(not ok for ok, _, _ in self.results):
                self.save_diagnostics()
        except SmokeError:
            self.save_diagnostics()
            raise
        finally:
            self.stop_qemu()
        return True


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--out", default="build/smoke")
    parser.add_argument("--timeout", type=float, default=420.0,
                        help="overall time budget in seconds")
    parser.add_argument("--boot-timeout", type=float, default=120.0)
    parser.add_argument("--app-timeout", type=float, default=45.0)
    parser.add_argument("--stress", type=int, default=0, metavar="CYCLES",
                        help="run the load test with this many cycles")
    parser.add_argument("--matrix", action="store_true",
                        help="run the smoke test on every machine variant")
    parser.add_argument("--selftest", action="store_true",
                        help="check the report of the self-test image "
                        "(--image build/selftest/gemos.img)")
    parser.add_argument("--boot", choices=("disk", "cdrom"), default="disk",
                        help="--image is a system disk, or an ISO with a "
                        "separate GemFS disk")
    parser.add_argument("--memory", type=int, default=128, metavar="MB")
    parser.add_argument("--no-data-disk", action="store_true")
    parser.add_argument("--data-disk", choices=("gemfs", "unsigned", "damaged"),
                        default="gemfs",
                        help="a fresh GemFS disk, random bytes, or a GemFS "
                        "disk with a wrong superblock checksum")
    parser.add_argument("--slow-writes", type=int, default=0, metavar="N",
                        help="let QEMU write at most N requests per second "
                        "to the data disk")
    parser.add_argument("--editor", action="store_true",
                        help="open, edit and save files in UTEXTEDIT.ELF")
    parser.add_argument("--explorer", action="store_true",
                        help="create and rename entries, then reopen after a reboot")
    parser.add_argument("--install", action="store_true",
                        help="--image is the install floppy: install GemOS on "
                        "an empty disk, then start it from there")
    parser.add_argument("--packages", action="store_true",
                        help="install packages from a floppy with Version "
                        "Manager, then restart")
    parser.add_argument("--upgrade-from", metavar="IMAGE",
                        help="a system disk of an older GemOS (make all in "
                        "its checkout): it installs this build's GEMOS.GPK "
                        "from a USB stick, then the smoke test runs on the "
                        "updated disk")
    parser.add_argument("--usb-controller", choices=("ohci", "uhci"), default="ohci")
    parser.add_argument("--usb-hubs", type=int, choices=(0, 1, 2), default=0)
    parser.add_argument("--preboot", action="store_true",
                        help="boot once on the new disks before the test")
    parser.add_argument("--disk-size", metavar="MB[,MB]",
                        help="the system disk grows to this size before the "
                        "first boot (and to the second one after --preboot)")
    parser.add_argument("--leftovers", action="store_true",
                        help="after --preboot, leave on the data disk what "
                        "a crash can leave; the kernel must free it")
    parser.add_argument("--expect-unchanged", action="append", default=[],
                        choices=("data", "boot", "files"),
                        help="compare the disk, boot area or files apart from the boot log")
    parser.add_argument("--no-acpi", action="store_true",
                        help="exercise the APM fallback on a machine without ACPI")
    parser.add_argument("--vga-mem", type=int, default=0, metavar="MB",
                        help="VRAM of the QEMU VGA (default: QEMU's 16)")
    parser.add_argument("--cpu", help="QEMU CPU model and feature flags")
    parser.add_argument("--resolution", default="1920x1080",
                        help="screen size the kernel should pick")
    parser.add_argument("--bpp", type=int, choices=(16, 24, 32), default=32,
                        help="colour depth the kernel should pick: colours "
                        "compare at that depth")
    parser.add_argument("--expect-log", action="append", default=[],
                        metavar="REGEX", help="must match the serial log")
    args = parser.parse_args()
    if args.matrix:
        return run_matrix(args)
    set_resolution(*(int(v) for v in args.resolution.split("x")))
    globals()["COLOR_BITS"] = (5, 6, 5) if args.bpp == 16 else (8, 8, 8)

    def on_signal(signum, _frame):
        raise SmokeError("interrupted by signal %d" % signum)

    signal.signal(signal.SIGTERM, on_signal)
    signal.signal(signal.SIGINT, on_signal)

    smoke = Smoke(args)
    error = None
    try:
        smoke.run()
    except SmokeError as exc:
        error = str(exc)
    except OSError as exc:
        error = "%s: %s" % (type(exc).__name__, exc)

    failed = [r for r in smoke.results if not r[0]]
    if error:
        print("ERROR  %s" % error, flush=True)
    if error or failed or not smoke.results:
        tail = smoke.log_text().splitlines()[-40:]
        if tail:
            print("---- last serial log lines ----")
            print("\n".join(tail))
            print("-------------------------------")
        print("SMOKE: FAIL (%d of %d checks failed%s); artifacts in %s" % (
            len(failed), len(smoke.results), ", " + error if error else "",
            smoke.out), flush=True)
        return 2 if error and not smoke.results else 1
    print("SMOKE: PASS (%d checks); artifacts in %s" % (
        len(smoke.results), smoke.out), flush=True)
    return 0


def run_matrix(args):
    """Run the smoke test once per MATRIX variant in its own QEMU."""
    here = os.path.abspath(__file__)
    failed = []
    deadline = time.monotonic() + args.timeout
    for index, (name, extra, logs) in enumerate(MATRIX):
        # what is left, shared by the variants still to run: the quick
        # ones leave time for the slow disk
        budget = (deadline - time.monotonic()) / (len(MATRIX) - index)
        cmd = [sys.executable, here, "--image", args.image,
               "--out", os.path.join(args.out, name),
               "--timeout", "%.0f" % max(budget, 1.0)] + extra
        for pattern in logs:
            cmd += ["--expect-log", pattern]
        print("== matrix: %s (%.0f s)" % (name, budget), flush=True)
        result = subprocess.run(cmd)
        if result.returncode != 0:
            failed.append(name)
    if failed:
        print("MATRIX: FAIL (%s)" % ", ".join(failed), flush=True)
        return 1
    print("MATRIX: PASS (%d variants)" % len(MATRIX), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
