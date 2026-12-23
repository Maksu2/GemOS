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
  * GemOS -> Shutdown turns the machine off (QEMU exits by itself) after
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

# The colors used by the desktop and its widgets (kernel/ui/theme.h).
DESKTOP_RGB = (0x17, 0x18, 0x1A)
BAR_RGB = (0x20, 0x21, 0x23)
PAPER_RGB = (0xF1, 0xEF, 0xE8)
INK_RGB = (0x19, 0x1A, 0x1B)
ACCENT_RGB = (0xB4, 0x54, 0x36)
SELECTION_RGB = (0xEA, 0xDE, 0xD3)
FRAME_RGB = (0x8D, 0x89, 0x81)
HEADER_RGB = (0xED, 0xEA, 0xE3)  # Files' column header (userland/explorer)
ERROR_RGB = (0x95, 0x3F, 0x32)
DOCK_HEIGHT = 32
REDESIGN_UI = False
CLIENT_TOP = 27
WINDOW_OVERHEAD = 28
START_BUTTON = None
LEGACY_THEME = (DESKTOP_RGB, BAR_RGB, PAPER_RGB, INK_RGB, ACCENT_RGB, SELECTION_RGB,
                FRAME_RGB, HEADER_RGB)

def set_shell_layout(redesign):
    global REDESIGN_UI, CLIENT_TOP, WINDOW_OVERHEAD, START_BUTTON, DOCK_HEIGHT
    global DESKTOP_RGB, BAR_RGB, PAPER_RGB, INK_RGB, ACCENT_RGB, SELECTION_RGB, FRAME_RGB, HEADER_RGB
    REDESIGN_UI = redesign
    CLIENT_TOP = 35 if redesign else 27
    WINDOW_OVERHEAD = CLIENT_TOP + 1
    DOCK_HEIGHT = 44 if redesign else 32
    START_BUTTON = (26, SCREEN_SIZE[1] // UI_SCALE - 22)
    theme = ((0x24, 0x31, 0x3f), (0x16, 0x17, 0x1a), (0xfb, 0xfa, 0xf7),
             (0x12, 0x12, 0x12), (0xb4, 0x44, 0x1a), (0xb4, 0x44, 0x1a),
             (0x2f, 0x2d, 0x29), (0xfb, 0xfa, 0xf7)) if redesign else LEGACY_THEME
    (DESKTOP_RGB, BAR_RGB, PAPER_RGB, INK_RGB, ACCENT_RGB, SELECTION_RGB,
     FRAME_RGB, HEADER_RGB) = theme

def start_position(x, y):
    """Point relative to the bottom-anchored 420×444 Start panel."""
    return x + 6, y + SCREEN_SIZE[1] // UI_SCALE - DOCK_HEIGHT - 452



def set_resolution(width, height):
    global UI_SCALE, SCREEN_SIZE
    SCREEN_SIZE = (width, height)
    UI_SCALE = 2 if width >= 1920 and height >= 1080 else 1

def wallpaper_sky(y, height):
    """The vertical gradient outside the built-in wallpaper's crystal."""
    mid = height // 2
    if y < mid:
        a, b, offset, span = (18, 27, 45), (29, 41, 69), y, mid
    else:
        a, b, offset, span = (29, 41, 69), (17, 26, 43), y - mid, height - mid
    return tuple((x * (span - offset) + z * offset) // span for x, z in zip(a, b))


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


# (program, menu to open, item to click, whether its client area updates
# by itself: ABOUT.ELF redraws its uptime once a second through
# console_present, a redraw requested by a syscall, not by input)
APPS = [
    ("UTERM.ELF", MENU_APPS, menu_item(130, 1), False),    # Apps -> Terminal
    ("ABOUT.ELF", MENU_GEMOS, menu_item(60, 0), True),     # GemOS -> About
    ("UTEXTEDIT.ELF", MENU_APPS, menu_item(130, 3), False),  # Apps -> Text Editor
]


HOSTED_LABELS = {"UTERM.ELF": "terminal", "UTEXTEDIT.ELF": "text editor",
                 "ABOUT.ELF": "about", "HELLO.ELF": "hello"}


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

    # Points on the window (kernel/gui/wm/wm.c: 1 px border, 26 px title
    # bar and 20 px controls with a 2 px gap).
    def title_bar(self):
        """On the title bar, away from the title text and the buttons."""
        return (self.x + (105 if REDESIGN_UI else self.w - 100), self.y + 3)

    def close_button(self):
        return (self.x + self.w - (20 if REDESIGN_UI else 15), self.y + (17 if REDESIGN_UI else 14))

    def minimize_button(self):
        return (self.x + self.w - (100 if REDESIGN_UI else 59), self.y + (17 if REDESIGN_UI else 14))

    def maximize_button(self):
        return (self.x + self.w - (60 if REDESIGN_UI else 37), self.y + (17 if REDESIGN_UI else 14))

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

    def grid(self):
        """The console cells that fit the window (kernel/console.c)."""
        return (self.w - 2 - 16) // 8, (self.h - WINDOW_OVERHEAD - 16) // 15

    def focus_rule(self):
        return (self.x + self.w - (150 if REDESIGN_UI else 100), self.y + (3 if REDESIGN_UI else 25))

    def client(self):
        return (self.x + 4, self.y + WINDOW_OVERHEAD, self.x + self.w - 4,
                self.y + self.h - 4)

    def console_cell(self, row, col):
        """The middle of a hosted console's cell (kernel/console.c: 8x15
        cells after 8 px of padding), clear of a glyph that sticks out of
        its neighbour and of the cursor line at the bottom."""
        x = self.x + 9 + 8 * col
        y = self.y + CLIENT_TOP + 8 + 15 * row
        return (x + 2, y + 1, x + 6, y + 12)

    def inked_cells(self, image, row, cols):
        """The columns of a console row whose cell differs from the background."""
        def inked(col):
            area = image.logical_area(self.console_cell(row, col))
            return not all_color(area, DESKTOP_RGB)
        return [col for col in cols if inked(col)]

    def console_rows(self, first, last):
        """Rows of a hosted console (kernel/console.c: 8 px padding, 15 px
        lines), x0, y0, x1, y1 a pixel inside the cells."""
        return (self.x + 4, self.y + CLIENT_TOP + 9 + 15 * first, self.x + 680,
                self.y + CLIENT_TOP + 9 + 15 * (last + 1))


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

# Stress test: what to type into each program (QEMU sendkey names; no Esc
# and no "q", which close windows).
STRESS_TYPING = {
    "UTERM.ELF": ["h", "e", "l", "p", "ret", "p", "i", "d", "ret",
                  "t", "i", "c", "k", "s", "ret", "a", "b", "c", "ret"],
    "ABOUT.ELF": ["a", "b", "c", "spc", "ret", "backspace"],
    "UTEXTEDIT.ELF": ["h", "e", "l", "l", "o", "spc", "g", "e", "m", "ret",
                      "x", "y", "z", "backspace", "ret"],
}
# Mouse path over the windows, the desktop and the dock (no clicks).
STRESS_WIGGLE = [(300, 200), (700, 300), (500, 480), (880, 520), (200, 400),
                 (640, 140), (60, 300)]


# --editor: UTEXTEDIT.ELF with files. Its console is 84x28 cells.
# Questions are drawn as a box over rows 8-12 and columns 6-77
# (userland/textedit/textedit_theme.h); the status line is row 26 and the
# shortcuts are row 27, the last one.
EDITOR_COLS = 84
EDITOR_BOX_ROWS = (8, 12)
EDITOR_BOX_COLS = (6, 77)
EDITOR_STATUS_ROWS = (26, 26)
EDITOR_MENU = (MENU_APPS, menu_item(130, 3))     # Apps -> Text Editor
EXPLORER_MENU = (MENU_APPS, menu_item(130, 0))   # Apps -> File Explorer
LOG_VIEWER_MENU = (MENU_APPS, menu_item(130, 2))  # Apps -> Log Viewer


EXPLORER_ROW_HEIGHT = 24

# kernel/ui/textcon.c: the background of the panic screen
PANIC_RGB = (0x8B, 0x2E, 0x1F)

# --install: the empty disk GemOS Setup installs to
INSTALL_DISK_SIZE = 64 * 1024 * 1024

# --packages: Version Manager and the apps the packages put in the menu
VERSIONS_MENU = (MENU_APPS, menu_item(130, 4))    # Apps -> Version Manager
HELLO_MENU = (MENU_APPS, menu_item(130, 7))       # Apps -> Hello (installed)
TEST_SYSTEM_VERSION = "9.9.9-smoke"
MKGPK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkgpk")
MKFLOPPY = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkfloppy")
MKISO = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkiso")
MKSTICK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkstick")
ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CD_DRIVE = "file=%s,if=ide,index=2,media=cdrom,format=raw"  # secondary master


def explorer_list_y(window):
    # 27 px of window chrome, 32 px toolbar, 25 px column header.
    return window.y + CLIENT_TOP + (44 if REDESIGN_UI else 32) + 25


def explorer_entry(window, row):
    """Click inside a visible row of the Explorer."""
    return (window.x + (180 if REDESIGN_UI else 65),
            explorer_list_y(window) + row * (28 if REDESIGN_UI else EXPLORER_ROW_HEIGHT) + 12)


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
NEW_TEXT_FILE = EXPLORER_HOME + "/New Text.txt"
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
EDITOR_SELECTED_RGB = (0x7A, 0x3E, 0x2B)  # GEMOS_CONSOLE_STYLE_SELECTED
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


def title_bar_problem(image, window):
    color = image.logical_rgb(window.focus_rule())
    if color == ((0xeb, 0xe8, 0xe1) if REDESIGN_UI else ACCENT_RGB):
        return None
    return "active title rule is #%02x%02x%02x" % color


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
        set_shell_layout(bool(found and re.search(r"\[WM\] Work area x=0 y=0 ", self.log_text())))
        return self.check(bool(found), "boot: [BOOT] Window Manager Active",
                          "%.1f s" % (time.monotonic() - start))

    def desktop(self):
        width, height = (v // UI_SCALE for v in SCREEN_SIZE)
        bar_point = (width - 2, height - 10)
        wallpaper = (width - 25, height // 2)
        built_in = "[GFX] Built-in wallpaper prepared" in self.log_text()
        background = (wallpaper_sky(wallpaper[1] * UI_SCALE, SCREEN_SIZE[1])
                      if built_in and not REDESIGN_UI else DESKTOP_RGB)

        def problem(image):
            if (image.width, image.height) != SCREEN_SIZE:
                return "screen is %dx%d" % (image.width, image.height)
            pane = image.logical_rgb((300, 5))
            expected = background if REDESIGN_UI else BAR_RGB
            if pane != expected:
                return "top edge pixel is #%02x%02x%02x" % pane
            bar = image.logical_rgb(bar_point)
            if bar != BAR_RGB:
                return "bottom bar pixel is #%02x%02x%02x" % bar
            wall = image.logical_rgb(wallpaper)
            if wall != background:
                return "wallpaper pixel is #%02x%02x%02x" % wall
            return None

        issue, seconds = self.watch_screen("desktop", problem, DESKTOP_TIMEOUT)
        return self.check(issue is None, "desktop: screendump shows wallpaper and taskbar",
                          issue or "desktop.png, %.1f s" % seconds)

    def launch_menu(self, label, menu, item, press=False):
        self.pointer.home()
        if REDESIGN_UI:
            self.pointer.move_to(START_BUTTON)
            self.pointer.click()
            for key in key_names(label):
                self.monitor.cmd("sendkey %s 60" % key)
                time.sleep(0.10)
            self.monitor.cmd("sendkey ret")
            return
        self.pointer.move_to(menu)
        self.pointer.click()
        time.sleep(0.4)
        self.pointer.move_to(item)
        if press:
            self.pointer.press()
        else:
            self.pointer.click()

    def low_depth_theme(self):
        if not REDESIGN_UI or self.args.bpp != 16:
            return
        tokens = {"desk": "DESKTOP", "edge": "FRAME", "hover": "HOVER",
                  "chrome-off": "CHROME_OFF", "chrome": "CHROME", "win": "PAPER",
                  "bar": "BAR", "bar-btn": "BAR_BUTTON", "bar-hi": "BAR_HI", "accent": "ACCENT"}
        with open(os.path.join(ROOT_DIR, "kernel", "ui", "theme.h")) as source:
            values = dict(re.findall(r"^#define UI_(\w+) 0x([0-9A-Fa-f]{6})$", source.read(), re.M))
        colors = {display: tuple(bytes.fromhex(values[token])) for display, token in tokens.items()}
        def quantize(color):
            return tuple(c & mask for c, mask in zip(color, (248, 252, 248)))

        expected_exceptions = {("hover", "chrome-off"), ("edge", "desk")}
        pairs = (("hover", "chrome"), ("chrome", "win"), ("chrome", "chrome-off"),
                 ("bar", "bar-btn"), ("bar-btn", "bar-hi"), ("accent", "win"),
                 *sorted(expected_exceptions))
        for pair in pairs:
            a, b = (quantize(colors[name]) for name in pair)
            delta = tuple(abs(x - y) for x, y in zip(a, b))
            message = "%s / %s: %s vs %s, delta %s" % (*pair, a, b, delta)
            if min(delta) < 8 and pair in expected_exceptions:
                print("NOTE  RGB565 approved HTML exception: " + message, flush=True)
            else:
                self.check(min(delta) >= 8, "RGB565 adjacent UI colours", message)

    def frame_counts(self, wait=True):
        """Full, partial and cursor frames so far, from the last "[GFX]
        Frames" line once the GUI loop has had the time to log every frame
        drawn. Without wait, the last line as it is: enough for the full
        count when no full frame was drawn in the last two seconds."""
        if wait:
            time.sleep(FRAMES_LOG_DELAY)
        found = FRAMES_RE.findall(self.log_text())
        return tuple(int(v) for v in found[-1]) if found else (0, 0, 0)

    def cursor_frames(self):
        """A mouse move that changes nothing else draws only the cursor
        again: no full frame, and the wallpaper pixels under the old
        cursor agree with a frame captured before the move."""
        full0, partial0, cursor0 = self.frame_counts()
        self.pointer.home()
        before = self.screendump("cursor-before", save=False)
        for point in CURSOR_PATH:
            self.pointer.move_to(point)
        full1, partial1, cursor1 = self.frame_counts()
        # a new minute on the clock may take one partial frame
        self.check(full1 == full0 and partial1 - partial0 <= 1 and
                   cursor1 - cursor0 >= 10,
                   "frames: moving the mouse over the desktop draws only the "
                   "cursor", "%d full frames, %d partial, %d cursor frames"
                   % (full1 - full0, partial1 - partial0, cursor1 - cursor0))

        image = self.screendump("cursor-moved")
        s = UI_SCALE
        px, py = CURSOR_PATH[-1]
        x0, y0 = (px - 2) * s, (py - 2) * s  # the arrow, with a margin
        x1 = (px + CURSOR_SIZE[0] + 2) * s
        y1 = (py + CURSOR_SIZE[1] + 2) * s
        stride = image.width * 3
        bad = []
        for y in range((20 if REDESIGN_UI else 30) * s, (SCREEN_SIZE[1] // s - DOCK_HEIGHT - 2) * s):
            row = image.pixels[y * stride:(y + 1) * stride]
            original = before.pixels[y * stride:(y + 1) * stride]
            if y0 <= y < y1:
                row = row[:x0 * 3] + row[x1 * 3:]
                original = original[:x0 * 3] + original[x1 * 3:]
            if row != original:
                bad.append(y // s)
        self.check(not bad, "frames: no trace of the cursor on the wallpaper",
                   "cursor-moved.png, %s" % (
                       "rows with other pixels: %s" % spans(sorted(set(bad)))
                       if bad else "wallpaper matches the starting frame"))

    def clock(self):
        """The clock in the topbar shows the new minute by itself: the GUI
        loop asks for a frame when it changes. No input is sent, and
        nothing else on the empty desktop asks for one."""
        width = SCREEN_SIZE[0] // UI_SCALE
        height = SCREEN_SIZE[1] // UI_SCALE
        area = ((width - 80, height - 36, width - 5, height - 18) if REDESIGN_UI
                else (width - 82, 4, width - 20, 26))
        if time.monotonic() > self.clock_flip_at - 1.0:
            self.clock_flip_at += 60  # too late for this one: the next
        before = self.screendump("clock-before").logical_area(area)
        time.sleep(max(0.0, self.clock_flip_at - time.monotonic()))
        issue, seconds = self.watch_screen(
            "clock-after", lambda image: None
            if image.logical_area(area) != before else "the clock is the same",
            10.0)
        self.check(issue is None, "frames: the clock shows the new minute by "
                   "itself", "clock-before.png, clock-after.png, %s"
                   % (issue or "%.1f s after the minute" % seconds))

    def menu_hover_frames(self):
        """Hover over two items without replacing the whole frame."""
        if REDESIGN_UI:
            self.pointer.home()
            self.pointer.move_to(START_BUTTON)
            self.pointer.click()
            checks = (start_position(29, 100), start_position(129, 100))
            self.pointer.move_to(start_position(60, 110))
            issue, _ = self.watch_screen(
                "menu-first", lambda im: None if im.logical_rgb(checks[0]) == (0xdc, 0xd8, 0xcf)
                else "first tile is not highlighted", self.args.app_timeout)
            self.check(issue is None, "menu: first Start tile highlights", issue or "")
            full0, partial0, _ = self.frame_counts()
            self.pointer.move_to(start_position(160, 110))
            issue, _ = self.watch_screen(
                "menu-second", lambda im: None
                if im.logical_rgb(checks[0]) == (0xf3, 0xf1, 0xec) and
                im.logical_rgb(checks[1]) == (0xdc, 0xd8, 0xcf)
                else "Start tile highlight did not move", self.args.app_timeout)
            self.check(issue is None, "menu: highlight follows the mouse", issue or "")
            full1, partial1, _ = self.frame_counts()
            self.check(full1 == full0 and partial1 > partial0, "frames: Start hover is partial")
            self.monitor.cmd("sendkey esc")
            issue, _ = self.watch_screen(
                "menu-closed", lambda im: None if im.logical_rgb(checks[0]) == DESKTOP_RGB
                else "Start panel is still open", self.args.app_timeout)
            self.check(issue is None, "menu: Esc closes Start", issue or "")
            return

        samples = (menu_item(18, 0), menu_item(18, 1))

        def highlight_problem(image, item):
            colors = tuple(image.logical_rgb(point) for point in samples)
            expected = (SELECTION_RGB, PAPER_RGB)
            if item == 1:
                expected = expected[::-1]
            return None if colors == expected else "menu item highlight did not move"

        self.pointer.home()
        self.pointer.move_to(MENU_GEMOS)
        self.pointer.click()
        self.pointer.move_to(menu_item(60, 0))
        issue, _ = self.watch_screen(
            "menu-first", lambda image: highlight_problem(image, 0),
            self.args.app_timeout,
        )
        if self.check(issue is None, "menu: first item highlights", issue or ""):
            full0, partial0, _ = self.frame_counts()
            self.pointer.move_to(menu_item(60, 1))
            issue, _ = self.watch_screen(
                "menu-second", lambda image: highlight_problem(image, 1),
                self.args.app_timeout,
            )
            self.check(issue is None, "menu: the highlight moves to the second item",
                       issue or "")
            full1, partial1, _ = self.frame_counts()
            self.check(full1 == full0 and partial1 > partial0,
                       "frames: menu hover draws a partial frame",
                       "%d full, %d partial" % (full1 - full0, partial1 - partial0))
        self.pointer.move_to(MENU_APPS)
        self.pointer.click()
        issue, _ = self.watch_screen(
            "menu-switched",
            lambda image: None
            if image.logical_rgb((18, 41)) == image.logical_rgb((image.width // UI_SCALE - 25, 41))
            and image.logical_rgb((95, 41)) == PAPER_RGB
            else "Apps did not replace the GemOS menu",
            self.args.app_timeout,
        )
        self.check(issue is None, "menu: a single click switches the open menu",
                   issue or "")
        self.monitor.cmd("sendkey esc")

    def log_viewer(self):
        """The Log Viewer shows new log lines by itself: the GUI loop asks
        it once a second whether the log grew, and the kernel logs
        "[GFX] Frames" lines meanwhile. No input is sent while the test
        waits; then the close button closes the window."""
        placed_re = re.compile(r"\[WM\] Placed " + Window.GEOMETRY)
        before = len(placed_re.findall(self.log_text()))
        self.launch_menu("log viewer", *LOG_VIEWER_MENU)
        placed = self.wait_for(lambda t: list(placed_re.finditer(t))[before:],
                               self.args.app_timeout)
        if not placed:
            raise SmokeError("the Log Viewer opened no window")
        window = Window.parse(placed[0])
        # the first frame with the window rasterizes its font (up to 2 s
        # under TCG): the log is compared once it is on the screen and its
        # frames are logged
        issue, _ = self.watch_screen(
            "log-viewer", lambda image: title_bar_problem(image, window),
            WINDOW_TIMEOUT)
        if issue:
            raise SmokeError("the Log Viewer window is not on the screen: %s"
                             % issue)
        time.sleep(FRAMES_LOG_DELAY)
        first = self.screendump("log-viewer", save=False).logical_area(
            window.client())
        issue, seconds = self.watch_screen(
            "log-viewer", lambda image: None
            if image.logical_area(window.client()) != first
            else "the log in the window is the same", 6.0)
        self.check(issue is None, "frames: the Log Viewer shows new log lines "
                   "by itself", "log-viewer.png, %s"
                   % (issue or "%.1f s, no input" % seconds))
        self.pointer.home()
        self.pointer.move_to(window.close_button())
        self.pointer.click()

    def full_frame_reference(self, name):
        """Capture a completed reference repaint with the same cursor position."""
        back = (self.pointer.x, self.pointer.y)
        full0, _, _ = self.frame_counts(wait=False)
        if REDESIGN_UI:
            self.monitor.cmd("sendkey ctrl-alt-f12")
        else:
            self.pointer.move_to(MENU_GEMOS)
            self.pointer.click()
            time.sleep(0.4)
            self.monitor.cmd("sendkey esc")
            time.sleep(0.4)
            self.pointer.move_to(back)
        def repaint_logged(log):
            counts = FRAMES_RE.findall(log)
            return counts and int(counts[-1][0]) > full0

        if not self.wait_for(repaint_logged, 6.0):
            raise SmokeError("frames: explicit compositor refresh drew no full frame")
        return self.screendump(name)

    def same_as_full_frame(self, partial, full):
        """Pixels that differ between two screendumps, without the clock
        (it may have shown a new minute meanwhile)."""
        width = SCREEN_SIZE[0] // UI_SCALE
        height = SCREEN_SIZE[1] // UI_SCALE
        if REDESIGN_UI:
            work = height - DOCK_HEIGHT
            return (pixels_changed(partial.logical_area((0, 0, width, work)),
                                   full.logical_area((0, 0, width, work))) +
                    pixels_changed(partial.logical_area((0, work, width - 136, height)),
                                   full.logical_area((0, work, width - 136, height))))
        return (pixels_changed(partial.logical_area((0, 0, width - 90, 28)),
                               full.logical_area((0, 0, width - 90, 28))) +
                pixels_changed(partial.logical_area((0, 28, width, height)),
                               full.logical_area((0, 28, width, height))))

    def partial_frames(self):
        """Typing into UTERM.ELF draws only the window that changed: no
        full frame, and the screen is then exactly what a full frame draws
        (full_frame_reference)."""
        name, menu, item, _ = APPS[0]
        opened_re = re.compile(r"\[CONSOLE\] Opened PID=(\d+) handle=\d+ " +
                               Window.GEOMETRY)
        before = len(opened_re.findall(self.log_text()))
        self.launch_menu(HOSTED_LABELS[name], menu, item)
        opened = self.wait_for(lambda t: list(opened_re.finditer(t))[before:],
                               self.args.app_timeout)
        if not opened:
            raise SmokeError("frames: %s opened no window" % name)
        pid, window = opened[0].group(1), Window.parse(opened[0])
        self.pointer.home()
        self.pointer.move_to(window.title_bar())
        _, rows = window.grid()
        self.wait_cells("partial-ready", window, {rows - 1: range(2, 8)},
                        "frames: the Terminal prompt is ready for input")
        full0, partial0, _ = self.frame_counts()
        for key in ["h", "e", "l", "p", "ret"]:
            self.monitor.cmd("sendkey %s 65" % key)
            time.sleep(0.15)
        self.wait_cells("partial-command", window,
                        {3: [*range(2, 8), *range(9, 13)]},
                        "frames: the Terminal painted the submitted command")
        full1, partial1, _ = self.frame_counts()
        self.check(full1 == full0 and partial1 > partial0,
                   "frames: typing into %s draws only partial frames" % name,
                   "%d full, %d partial frames"
                   % (full1 - full0, partial1 - partial0))
        partial = self.screendump("partial-frames")
        full = self.full_frame_reference("full-frame")
        differ = self.same_as_full_frame(partial, full)
        self.check(differ == 0, "frames: the partial frames drew what a full "
                   "frame draws", "partial-frames.png, full-frame.png, %d "
                   "pixels differ" % differ)
        self.monitor.cmd("sendkey esc")
        if not self.wait_for(lambda t: "[PROC] Reaped PID=%s exit=0" % pid in t,
                             self.args.app_timeout):
            raise SmokeError("frames: %s (PID=%s) did not end with exit=0"
                             % (name, pid))

    def console_window(self, pid):
        """The window of a hosted app, from its "[CONSOLE] Opened" line."""
        match = re.search(r"\[CONSOLE\] Opened PID=%s handle=\d+ " % pid +
                          Window.GEOMETRY, self.log_text())
        if not match:
            raise SmokeError("no window geometry in the log for PID=%s" % pid)
        return Window.parse(match)

    def run_app(self, name, menu, item, updates_itself):
        def press():
            self.launch_menu(HOSTED_LABELS[name], menu, item, press=True)
        return self.run_program(name, press, updates_itself)

    def run_program(self, name, press, updates_itself, shot=None):
        """press() presses the mouse button where it starts the program
        name; then the program opens its window, closes on Esc and is
        reaped with exit=0."""
        spawn_re = re.compile(r"\[PROC\] Spawned PID=(\d+) " + re.escape(name))

        def spawned(text):
            return spawn_re.findall(text)

        before = len(spawned(self.log_text()))
        # The menu and the File Explorer start the program on the button
        # press. The button stays down until the window check is done, so
        # no input event can make the kernel redraw while the test waits
        # for the window.
        press()
        try:
            pids = self.wait_for(
                lambda t: spawned(t) if len(spawned(t)) > before else None,
                self.args.app_timeout)
            if not self.check(bool(pids), "%s: spawned" % name):
                return False
            pid = pids[-1]

            opened = self.wait_for(
                lambda t: "[CONSOLE] Opened PID=%s handle=" % pid in t,
                self.args.app_timeout)
            if not self.check(bool(opened), "%s: console window opened" % name,
                              "PID=%s" % pid):
                return False

            window = self.console_window(pid)
            self.check_window_drawn(name, window, shot)
        finally:
            try:
                self.pointer.release()
            except (OSError, SmokeError):
                pass  # QEMU is gone; the original error is reported

        if updates_itself:
            self.check_redraws_by_itself(name, window)

        self.monitor.cmd("sendkey esc")
        reap_re = re.compile(r"\[PROC\] Reaped PID=%s exit=(\d+)" % pid)
        reaped = self.wait_for(lambda t: reap_re.search(t),
                               self.args.app_timeout)
        if not reaped:
            return self.check(False, "%s: closed with Esc and reaped" % name,
                              "no Reaped line for PID=%s" % pid)
        return self.check(reaped.group(1) == "0",
                          "%s: closed with Esc and reaped" % name,
                          "PID=%s exit=%s" % (pid, reaped.group(1)))

    def check_redraws_by_itself(self, name, window):
        # Baseline: a frame that shows the window. The button release causes
        # one more frame, which a kernel that drops syscall redraw requests
        # would draw too, so the baseline must not be older than that frame.
        area = window.client()
        time.sleep(0.3)
        issue, _ = self.watch_screen(
            "updating", lambda image: title_bar_problem(image, window),
            WINDOW_TIMEOUT)
        if issue:
            return self.check(False, "%s: window redraws by itself" % name,
                              "window not on screen: %s" % issue)
        time.sleep(0.3)
        first = self.screendump("updating", save=False).logical_area(area)
        start = time.monotonic()
        while time.monotonic() - start < 5.0:
            time.sleep(0.5)
            if self.screendump("updating", save=False).logical_area(area) != first:
                return self.check(True, "%s: window redraws by itself" % name,
                                  "content changed after %.1f s, no input"
                                  % (time.monotonic() - start))
        return self.check(False, "%s: window redraws by itself" % name,
                          "unchanged for 5 s without input")

    def check_window_drawn(self, name, window, shot=None):
        shot = shot or name.split(".")[0].lower()

        issue, seconds = self.watch_screen(
            shot, lambda image: title_bar_problem(image, window),
            WINDOW_TIMEOUT)
        return self.check(issue is None,
                          "%s: window title bar on screen" % name,
                          "%s.png, %s" % (shot, issue or
                                          "%.1f s, no input" % seconds))

    # -- window placement ------------------------------------------------------
    def open_hosted_app(self, name, menu, item):
        """Start an app from a menu and return its PID and window."""
        opened_re = re.compile(r"\[CONSOLE\] Opened PID=(\d+) handle=\d+ " +
                               Window.GEOMETRY)
        before = len(opened_re.findall(self.log_text()))
        self.launch_menu(HOSTED_LABELS[name], menu, item)
        opened = self.wait_for(lambda t: list(opened_re.finditer(t))[before:],
                               self.args.app_timeout)
        if not opened:
            raise SmokeError("windows: %s opened no window" % name)
        return opened[0].group(1), Window.parse(opened[0])

    def open_about(self):
        return self.open_hosted_app(*APPS[1][:3])

    def drag_title_bar(self, window, point):
        """Drag the window by its title bar until the mouse is at point; the
        window the kernel logs when the button is released there, None if
        it logs none."""
        dropped_re = re.compile(r"\[WM\] Dropped " + Window.GEOMETRY)
        before = len(dropped_re.findall(self.log_text()))
        self.pointer.home()
        self.pointer.move_to(window.title_bar())
        self.pointer.press()
        self.pointer.move_to(point)
        time.sleep(0.3)
        self.pointer.release()
        dropped = self.wait_for(lambda t: list(dropped_re.finditer(t))[before:],
                                5.0)
        return Window.parse(dropped[0]) if dropped else None

    def windows(self):
        """Windows stay between the topbar and the dock (kernel/gui/wm)."""
        area_match = re.search(r"\[WM\] Work area " + Window.GEOMETRY,
                               self.log_text())
        if not self.check(area_match is not None, "windows: work area logged"):
            return
        area = Window.parse(area_match)
        self.check(True, "windows: work area", str(area))

        first_pid, first = self.open_about()
        second_pid, second = self.open_about()
        self.check(second.x == first.x + 24 and second.y == first.y + 24,
                   "windows: a second ABOUT.ELF window moves off the first "
                   "one's corner", "%s, then %s" % (first, second))

        bottom = area.y + area.h - CLIENT_TOP  # lowest top: the title bar stays
        height = SCREEN_SIZE[1] // UI_SCALE
        dropped = self.drag_title_bar(second, (second.title_bar()[0],
                                               height - DOCK_HEIGHT // 2))
        self.check(dropped is not None and dropped.y == bottom,
                   "windows: dragged onto the dock, the title bar stays "
                   "above it", "dropped %s" % dropped)
        if dropped is not None:
            # Move the title bar to the upper boundary of the work area.
            dropped = self.drag_title_bar(dropped, (dropped.title_bar()[0], 0 if REDESIGN_UI else 10))
            self.check(dropped is not None and dropped.y == area.y,
                       "windows: a drag to the top of the work area ends there",
                       "dropped %s" % dropped)

        for pid in (second_pid, first_pid):  # the focused one closes first
            self.monitor.cmd("sendkey esc")
            if not self.wait_for(
                    lambda t, p=pid: "[PROC] Reaped PID=%s " % p in t,
                    self.args.app_timeout):
                raise SmokeError("windows: ABOUT.ELF (PID=%s) did not close"
                                 % pid)

        placed = [Window.parse(m) for m in re.finditer(
            r"\[WM\] Placed " + Window.GEOMETRY, self.log_text())]
        outside = [str(w) for w in placed if not w.inside(area)]
        self.check(bool(placed) and not outside,
                   "windows: every window placed inside the work area",
                   "outside: %s" % ", ".join(outside[:3]) if outside
                   else "%d windows" % len(placed))

    # -- resizing windows -------------------------------------------------------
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

    def wait_cells(self, shot, window, rows, what):
        """Wait, without input, until each row of the console window has ink
        in exactly the columns given: {row: [columns]}."""
        cols = range(window.grid()[0])

        def problem(image):
            for row, inked in rows.items():
                found = window.inked_cells(image, row, cols)
                if found != list(inked):
                    return "row %d has ink in columns %s" % (row, spans(found))
            return None

        issue, _ = self.watch_screen(shot, problem, WINDOW_TIMEOUT)
        return self.check(issue is None, what, "%s.png%s" % (
            shot, ", " + issue if issue else ""))

    def window_resize(self):
        """Edges and corners resize the Terminal, the Text Editor and Files
        down to a smallest size; the maximize button fills the work area and
        gives the old frame back. The programs lay out their window again:
        the Terminal's prompt stays on its last row, the editor wraps its
        text at the new width, Files fills the new width."""
        area = self.work_area()
        full0, _, _ = self.frame_counts()
        pid, terminal = self.open_hosted_app(*APPS[0][:3])
        self.type_text("echo resized\n")
        prompt = range(2, 8)  # "gemos>" (userland/uterm2/term_theme.h)

        arrow = self.cursor_pixel(terminal.title_bar(), (0, 0, 0))
        double = self.cursor_pixel(terminal.bottom_right(), (255, 255, 255))
        self.check(arrow == (0, 0, 0) and double == (255, 255, 255),
                   "resize: the pointer is a double arrow over a corner",
                   "pixel under the pointer: #%02x%02x%02x on the title bar, "
                   "#%02x%02x%02x on the corner" % (arrow + double))

        corner = terminal.bottom_right()
        smaller = self.resize_drag(corner, (corner[0] - 160, corner[1] - 120))
        expected = Window(terminal.x, terminal.y, terminal.w - 160,
                          terminal.h - 120)
        if not self.check(str(smaller) == str(expected),
                          "resize: dragging the Terminal's corner resizes it",
                          "%s, expected %s" % (smaller, expected)):
            raise SmokeError("resize: the Terminal was not resized")
        cols, rows = smaller.grid()
        self.pointer.move_to((area.x + area.w - 20, area.y + 20))
        self.wait_cells("resize-terminal", smaller, {rows - 1: prompt},
                        "resize: the Terminal's prompt moves to its new last "
                        "row (%dx%d cells)" % (cols, rows))

        # an edge stops at the smallest size, the top edge at the topbar
        right = smaller.x + smaller.w
        narrow = self.resize_drag(smaller.left_edge(),
                                  (smaller.x + 500, smaller.left_edge()[1]))
        smallest = 40 * 8 + 16 + 2  # GEMOS_CONSOLE_RESIZE_MIN_COLS
        self.check(narrow is not None and narrow.w == smallest and
                   narrow.x + narrow.w == right,
                   "resize: the left edge stops at the smallest width",
                   "%s, %d px wide" % (narrow, smallest))
        if narrow is None:
            raise SmokeError("resize: the left edge did not resize")
        bottom = narrow.y + narrow.h
        tall = self.resize_drag(narrow.top_edge(),
                                (narrow.top_edge()[0], area.y - 20))
        self.check(tall is not None and tall.y == area.y and
                   tall.y + tall.h == bottom and tall.x == narrow.x,
                   "resize: the top edge stops at the work area", str(tall))
        if tall is None:
            raise SmokeError("resize: the top edge did not resize")
        self.pointer.move_to((area.x + area.w - 20, area.y + 20))
        _, rows = tall.grid()
        self.wait_cells("resize-tall", tall, {rows - 1: prompt},
                        "resize: the Terminal repainted after the top edge moved")
        partial = self.screendump("resize-partial")
        differ = self.same_as_full_frame(
            partial, self.full_frame_reference("resize-full"))
        self.check(differ == 0, "resize: the screen is then what a full "
                   "frame draws", "resize-partial.png, resize-full.png, "
                   "%d pixels differ" % differ)

        def click(point):
            def action():
                self.pointer.move_to(point)
                self.pointer.click()
            return action

        maximized = self.logged_frame("Maximized", click(tall.maximize_button()))
        self.check(str(maximized) == str(area),
                   "resize: the maximize button fills the work area",
                   "%s, work area %s" % (maximized, area))
        if maximized is None:
            raise SmokeError("resize: the Terminal was not maximized")
        cols, rows = maximized.grid()
        self.wait_cells("resize-maximized", maximized, {rows - 1: prompt},
                        "resize: the maximized Terminal has its prompt on "
                        "the last row (%dx%d cells)" % (cols, rows))
        restored = self.logged_frame("Restored",
                                     click(maximized.maximize_button()))
        self.check(str(restored) == str(tall),
                   "resize: the button again gives back the old frame",
                   "%s, before %s" % (restored, tall))
        self.monitor.cmd("sendkey esc")
        if not self.wait_for(lambda t: "[PROC] Reaped PID=%s exit=0" % pid in t,
                             self.args.app_timeout):
            raise SmokeError("resize: the Terminal (PID=%s) did not end with "
                             "exit=0" % pid)

        # the editor wraps a long line at the window's width
        pid, editor = self.editor_from_menu()
        if pid is None:
            return
        self.type_text("abcdefghij" * 7)
        start = editor.right_edge()
        narrow = self.resize_drag(start, (editor.x + 200, start[1]))
        if not self.check(narrow is not None and narrow.w == smallest,
                          "resize: the editor shrinks to the smallest width",
                          str(narrow)):
            return
        width = narrow.grid()[0] - 4  # the text between 2-cell margins
        self.pointer.move_to((area.x + area.w - 20, area.y + 20))
        self.wait_cells("resize-editor-narrow", narrow,
                        {2: range(2, 2 + width),
                         3: range(2, 2 + 70 - width)},
                        "resize: the editor wraps 70 letters after %d"
                        % width)
        maximized = self.logged_frame("Maximized",
                                      click(narrow.maximize_button()))
        if maximized is not None:
            self.pointer.move_to((area.x + area.w - 20, area.y + 20))
            self.wait_cells("resize-editor-maximized", maximized,
                            {2: range(2, 72), 3: []},
                            "resize: the maximized editor shows the 70 "
                            "letters on one row")
        since = len(self.log_text())
        self.monitor.cmd("sendkey esc")
        time.sleep(0.5)
        self.monitor.cmd("sendkey n")
        self.editor_ended(pid, "closed after resizing", since)

        # Files lays its list out for the new width
        if "[GemFS] Mounted" in self.log_text():
            files = self.open_explorer()
            wider = self.resize_drag(files.right_edge(),
                                     (files.right_edge()[0] + 100,
                                      files.right_edge()[1]))
            if self.check(wider is not None and wider.w == files.w + 100,
                          "resize: Files gets 100 px wider", str(wider)):
                right = wider.x + wider.w
                self.pointer.move_to((area.x + area.w - 20, area.y + 20))
                if REDESIGN_UI:
                    y = wider.y + CLIENT_TOP + 44 + 5
                    size_column = (right - 51, y, right - 16, y + 18)
                    def header_problem(image):
                        return ("Size did not move to the new edge"
                                if all_color(image.logical_area(size_column), PAPER_RGB) else None)
                else:
                    def header_problem(image):
                        point = (right - 20, wider.y + CLIENT_TOP + 32 + 12)
                        return None if image.logical_rgb(point) == HEADER_RGB else "old header is clipped"
                issue, _ = self.watch_screen("resize-files", header_problem, WINDOW_TIMEOUT)
                self.check(issue is None, "resize: Files redraws the header at the new width",
                           issue or "resize-files.png")
            self.pointer.move_to((wider or files).close_button())
            self.pointer.click()
        full1, _, _ = self.frame_counts()
        self.check(full1 == full0 + 1,
                   "frames: resizing and maximizing draw only partial frames",
                   "%d full frames (one is the reference)" % (full1 - full0))

    def console_grid(self):
        """Every character of a hosted console sits in its own cell: typed
        text of wide and narrow letters fills exactly as many cells."""
        typed = "WiWiWiWiWi"
        row, col = 2, 2  # UTEXTEDIT's body (userland/textedit/textedit_theme.h)
        pid, window = self.editor_from_menu()
        if pid is None:
            return
        self.type_text(typed)
        time.sleep(1.0)
        image = self.screendump("console-grid")
        inked = window.inked_cells(image, row,
                                   range(col, col + len(typed) + 8))
        expected = list(range(col, col + len(typed)))
        self.check(inked == expected,
                   "console: %d letters fill exactly %d cells" %
                   (len(typed), len(typed)),
                   "console-grid.png, cells with ink in row %d: %s" %
                   (row, inked))
        since = len(self.log_text())
        self.monitor.cmd("sendkey esc")
        time.sleep(0.5)
        self.monitor.cmd("sendkey n")
        self.editor_ended(pid, "the grid test closes it", since)

    # -- File Explorer -----------------------------------------------------------
    def window_focus(self):
        """A hidden Explorer cannot close itself or keep the Terminal
        unfocused. Opening and closing windows, the dock, minimizing and
        focus changes draw no full frame, and the screen after them is what
        a full frame draws."""
        full0, partial0, _ = self.frame_counts(wait=False)
        explorer = self.open_explorer()
        pid, terminal = self.open_hosted_app(*APPS[0][:3])
        if REDESIGN_UI:
            # Put the stale close coordinate over the Terminal title, clear of its own actions.
            x, y = terminal.title_bar()
            terminal = self.drag_title_bar(terminal, (x + 20, y + explorer.y - terminal.y))
            if terminal is None:
                raise SmokeError("could not reposition Terminal for focus test")
        width, height = (v // UI_SCALE for v in SCREEN_SIZE)
        dock = (73 if REDESIGN_UI else 16, height - DOCK_HEIGHT // 2)
        outside = (width - 20, 48)

        def click(point):
            self.pointer.move_to(point)
            self.pointer.click()

        click(dock)
        self.check_window_drawn("focus: Explorer selected in the dock", explorer,
                                "focus-before-minimize")
        click(explorer.minimize_button())
        self.pointer.move_to(outside)
        if not self.check_window_drawn("focus: Terminal after minimizing Explorer",
                                       terminal, "focus-after-minimize"):
            raise SmokeError("minimizing an active window did not transfer focus")

        area = terminal.client()
        before = self.screendump("focus-baseline", save=False).logical_area(area)
        since = len(self.log_text())
        click(explorer.close_button())  # the hidden window used to close here
        self.pointer.move_to(outside)
        self.type_text("help\n")
        issue, _ = self.watch_screen(
            "focus-terminal-input",
            lambda image: None if title_bar_problem(image, terminal) is None
            and image.logical_area(area) != before
            else "the terminal did not receive input",
            self.args.app_timeout,
        )
        self.check(issue is None and "[WM] Close Window" not in self.log_text()[since:],
                   "focus: the click and keyboard input reach the visible Terminal",
                   issue or "")

        # Close the Terminal while Explorer is still hidden, then click
        # the wallpaper at the hidden window's former close button.
        self.monitor.cmd("sendkey esc")
        ended = self.wait_for(lambda text: "[PROC] Reaped PID=%s exit=0" % pid in text,
                              self.args.app_timeout)
        if not self.check(bool(ended), "focus: Esc closes the focused Terminal"):
            raise SmokeError("could not reach the desktop with only Explorer minimized")
        since = len(self.log_text())
        click(explorer.close_button())
        click(dock)
        restored = self.check_window_drawn("focus: Explorer restored from the dock",
                                           explorer, "focus-restored")
        self.check(restored and "[WM] Close Window" not in self.log_text()[since:],
                   "focus: a click on the wallpaper leaves the hidden Explorer intact")
        full1, partial1, _ = self.frame_counts()
        self.check(full1 == full0 and partial1 > partial0,
                   "frames: opening, focusing, minimizing, restoring and "
                   "closing windows draw only partial frames",
                   "%d full, %d partial frames" % (full1 - full0,
                                                   partial1 - partial0))
        if restored:
            self.pointer.move_to(outside)
            partial = self.screendump("clicks-partial")
            differ = self.same_as_full_frame(
                partial, self.full_frame_reference("clicks-full"))
            self.check(differ == 0, "frames: after the clicks the screen is "
                       "what a full frame draws",
                       "clicks-partial.png, clicks-full.png, %d pixels differ"
                       % differ)
            click(explorer.close_button())

    def wait_explorer_path(self, path):
        opened = re.compile(r"\[EXPLORER\] Opened (.*)\r?\n")

        def listed(text):
            paths = opened.findall(text)
            return paths and paths[-1].rstrip("\r") == path

        if not self.wait_for(listed, self.args.app_timeout):
            raise SmokeError("Explorer did not list " + path)

    def explorer_up(self, window):
        self.pointer.move_to((window.x + (59 if REDESIGN_UI else 27), window.y + CLIENT_TOP + 15))
        self.pointer.click()

    def open_explorer(self, root=False):
        """Open File Explorer in Home. Use Up to reach programs at the root."""
        placed_re = re.compile(r"\[WM\] Placed " + Window.GEOMETRY)
        before = len(placed_re.findall(self.log_text()))
        self.launch_menu("files", *EXPLORER_MENU)
        placed = self.wait_for(lambda t: list(placed_re.finditer(t))[before:],
                               self.args.app_timeout)
        if not placed:
            raise SmokeError("the File Explorer opened no window")
        window = Window.parse(placed[0])
        self.wait_explorer_path(EXPLORER_HOME)
        if not self.check_window_drawn("File Explorer in Home", window, "explorer-ready"):
            raise SmokeError("File Explorer did not draw its home window")
        if root:
            self.explorer_up(window)
            self.wait_explorer_path("/")
        return window

    def file_explorer(self):
        """Select a row and launch a program from the disk."""
        if "[GemFS] Mounted" not in self.log_text():
            print("SKIP  explorer: no file system, no programs to start",
                  flush=True)
            return
        self.window_focus()
        explorer = self.open_explorer(root=True)
        about = explorer_entry(explorer, EXPLORER_ABOUT)
        self.pointer.home()
        self.pointer.move_to(about)
        self.pointer.click()                   # select
        self.pointer.move_to((explorer.x + 40, explorer.y + explorer.h - 60))
        def selection_problem(image):
            if REDESIGN_UI:
                good = image.logical_rgb((explorer.x + 145, about[1])) == ACCENT_RGB
            else:
                good = (image.logical_rgb((explorer.x + 1, about[1])) == ACCENT_RGB and
                        image.logical_rgb((explorer.x + 5, about[1])) == SELECTION_RGB)
            return None if good else "the selected row lost its indication after release"
        issue, _ = self.watch_screen("explorer-selected", selection_problem, WINDOW_TIMEOUT)
        self.check(issue is None, "explorer: a click selects the ABOUT.ELF row",
                   issue or "explorer-selected.png")

        def open_about():
            self.pointer.move_to(about)
            self.pointer.click()
            self.pointer.press()
        self.run_program("/ABOUT.ELF", open_about, False,
                         shot="explorer-about")

        # a program without a window
        spawn_re = re.compile(r"\[PROC\] Spawned PID=(\d+) /USRSMOKE\.ELF")
        before = len(spawn_re.findall(self.log_text()))
        self.pointer.move_to(explorer_entry(explorer, EXPLORER_USRSMOKE))
        self.pointer.double_click()
        pids = self.wait_for(lambda t: spawn_re.findall(t)[before:],
                             self.args.app_timeout)
        reaped = pids and self.wait_for(
            lambda t: re.search(r"\[PROC\] Reaped PID=%s exit=(-?\d+)"
                                % pids[0], t), self.args.app_timeout)
        self.check(bool(reaped) and reaped.group(1) == "42",
                   "explorer: /USRSMOKE.ELF, a program without a window, "
                   "runs and exits", "PID=%s exit=%s"
                   % (pids[0] if pids else "none",
                      reaped.group(1) if reaped else "none"))

    # -- stress test -----------------------------------------------------------
    def burst(self, keys):
        """Input while programs start or exit: small mouse moves and keys."""
        for key in keys:
            self.monitor.cmd("mouse_move 3 2")
            self.monitor.cmd("sendkey %s" % key)
            self.monitor.cmd("mouse_move -3 -2")
            time.sleep(0.03)

    def stress_open(self, name, menu, item):
        opened_re = re.compile(r"\[CONSOLE\] Opened PID=(\d+) ")
        before = len(opened_re.findall(self.log_text()))
        self.launch_menu(HOSTED_LABELS[name], menu, item, press=True)
        self.burst(["a", "b"])        # typed while the program starts
        if not REDESIGN_UI:
            self.pointer.release()
        opened = self.wait_for(
            lambda t: opened_re.findall(t)[before:], self.args.app_timeout)
        if not opened:
            raise SmokeError("stress: %s did not open a window" % name)
        for key in STRESS_TYPING[name]:
            self.monitor.cmd("sendkey %s" % key)
            time.sleep(0.02)
        return opened[0]

    def stress(self):
        cycles = self.args.stress
        start = time.monotonic()
        spawn_re = re.compile(r"\[PROC\] Spawned PID=(\d+) ")
        reap_re = re.compile(r"\[PROC\] Reaped PID=(\d+) exit=(-?\d+)")
        for cycle in range(cycles):
            if time.monotonic() > self.deadline:
                raise SmokeError("stress: time budget used up after %d cycles"
                                 % cycle)
            pids = [self.stress_open(name, menu, item)
                    for name, menu, item, _ in APPS]
            windows = [self.console_window(pid) for pid in pids]
            for point in STRESS_WIGGLE:
                self.pointer.move_to(point)
            # close from the top window down, alternating Esc and the button
            for (name, _, _, _), pid, window in reversed(
                    list(zip(APPS, pids, windows))):
                if cycle % 2 == 0:
                    self.monitor.cmd("sendkey esc")
                else:
                    self.pointer.home()
                    self.pointer.move_to(window.close_button())
                    self.pointer.click()
                if name == "UTEXTEDIT.ELF":
                    # it asks about the text typed into it: discard
                    self.monitor.cmd("sendkey n")
                self.burst(["x", "y"])    # goes to the next window down
                if not self.wait_for(
                        lambda t, p=pid: "[PROC] Reaped PID=%s " % p in t,
                        self.args.app_timeout):
                    raise SmokeError("stress: cycle %d, %s (PID=%s) was not "
                                     "reaped" % (cycle + 1, name, pid))
            print("  cycle %d/%d done (%.0f s)" % (cycle + 1, cycles,
                                                   time.monotonic() - start),
                  flush=True)

        text = self.log_text()
        pids = spawn_re.findall(text)
        reaped = dict(reap_re.findall(text))
        opened = re.findall(r"\[CONSOLE\] Opened PID=(\d+) ", text)
        self.check(len(pids) == 3 * cycles,
                   "stress: %d programs started" % (3 * cycles),
                   "%d Spawned lines" % len(pids))
        self.check(sorted(opened) == sorted(pids),
                   "stress: every program opened its window",
                   "%d of %d" % (len(opened), len(pids)))
        missing = [p for p in pids if p not in reaped]
        bad_exit = ["%s:%s" % (p, reaped[p]) for p in pids
                    if p in reaped and reaped[p] != "0"]
        self.check(not missing and not bad_exit,
                   "stress: every program reaped with exit=0",
                   "missing %s, exit %s" % (missing[:5], bad_exit[:5])
                   if missing or bad_exit else "%d reaped" % len(pids))

        def no_window(image):
            for window in windows:
                if title_bar_problem(image, window) is None:
                    return "a window is still open at %s" % window
            return None

        time.sleep(1.0)
        issue, _ = self.watch_screen("stress-end", no_window, 5.0)
        self.check(issue is None, "stress: desktop empty at the end",
                   issue or "stress-end.png")
        self.check(True, "stress: %d cycles" % cycles,
                   "%.0f s" % (time.monotonic() - start))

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

    def start_editor(self, start, what):
        """Start UTEXTEDIT.ELF with start() (a click somewhere); its PID and
        window once the window is on the screen, (None, None) if it did not
        get there."""
        spawn_re = re.compile(r"\[PROC\] Spawned PID=(\d+) UTEXTEDIT\.ELF")
        before = len(spawn_re.findall(self.log_text()))
        start()
        pids = self.wait_for(lambda t: spawn_re.findall(t)[before:],
                             self.args.app_timeout)
        if not self.check(bool(pids), "editor: %s starts UTEXTEDIT.ELF" % what):
            return None, None
        pid = pids[0]
        opened = self.wait_for(
            lambda t: "[CONSOLE] Opened PID=%s handle=" % pid in t,
            self.args.app_timeout)
        if not self.check(bool(opened), "editor: its window opened",
                          "PID=%s" % pid):
            return None, None
        window = self.console_window(pid)
        if not self.check_window_drawn("UTEXTEDIT.ELF", window):
            return None, None
        time.sleep(0.5)  # the first frame of the editor itself
        return pid, window

    def editor_from_menu(self):
        def click():
            self.launch_menu("text editor", *EDITOR_MENU)
        return self.start_editor(click, "launching Text Editor")

    def editor_exited(self, pid):
        return "[PROC] Reaped PID=%s " % pid in self.log_text()

    def editor_ended(self, pid, what, since):
        """The editor ended with exit=0 in the log after offset since: the
        length of the log before the key or click that should end it."""
        reap_re = re.compile(r"\[PROC\] Reaped PID=%s exit=(-?\d+)" % pid)
        reaped = self.wait_for(lambda t: reap_re.search(t, since),
                               self.args.app_timeout)
        return self.check(bool(reaped) and reaped.group(1) == "0",
                          "editor: %s" % what,
                          "PID=%s exit=%s" % (pid, reaped.group(1) if reaped
                                               else "none"))

    def editor_running(self, pid, what):
        time.sleep(1.5)
        return self.check(not self.editor_exited(pid), "editor: %s" % what,
                          "PID=%s still running" % pid)

    def editor_box(self, shot, pid, window, reference, shown, what):
        """Wait, without input, until the question box is on the screen
        (the box area differs from reference) or gone again. A window that
        closed changes the area too, so the editor must still run."""
        box = window.console_rows(*EDITOR_BOX_ROWS)

        def problem(image):
            if self.editor_exited(pid):
                return "UTEXTEDIT.ELF (PID=%s) has exited" % pid
            changed = pixels_changed(reference, image.logical_area(box))
            if shown and changed < 400:
                return "box area unchanged (%d pixels)" % changed
            if not shown and changed > 50:
                return "box area still differs (%d pixels)" % changed
            return None

        issue, seconds = self.watch_screen(shot, problem, WINDOW_TIMEOUT)
        return self.check(issue is None, "editor: %s" % what,
                          "%s.png, %s" % (shot, issue or "%.1f s" % seconds))

    def question_box_grid(self, window):
        """The question box lines up with the console grid: its lines of '-'
        fill its columns, and its empty row (the "Save the changes"
        question has no file name line) has a bar at either end."""
        first, last = EDITOR_BOX_COLS
        top, bottom = EDITOR_BOX_ROWS
        middle = (top + bottom) // 2
        image = self.screendump("editor-box-grid")
        wanted = {top: list(range(first, last + 1)), middle: [first, last],
                  bottom: list(range(first, last + 1))}
        found = {row: window.inked_cells(image, row, range(EDITOR_COLS))
                 for row in wanted}
        self.check(found == wanted,
                   "editor: the question box lines up with the grid",
                   "editor-box-grid.png, cells with ink: " +
                   "; ".join("row %d: %s" % (row, spans(found[row]))
                             for row in sorted(found)))

    def editor(self):
        start = time.monotonic()

        # a new document: Esc and the close button ask before closing
        pid, window = self.editor_from_menu()
        if pid is None:
            return
        box = window.console_rows(*EDITOR_BOX_ROWS)
        self.type_text("first line\nsecond")
        time.sleep(1.0)
        before = self.screendump("editor-typed").logical_area(box)
        self.monitor.cmd("sendkey esc")
        self.editor_box("editor-question", pid, window, before, True,
                        "Esc with unsaved text asks first")
        self.question_box_grid(window)
        self.editor_running(pid, "the window stays while it asks")
        self.monitor.cmd("sendkey esc")
        self.editor_box("editor-cancelled", pid, window, before, False,
                        "Esc in the question cancels it")
        self.pointer.home()
        self.pointer.move_to(window.close_button())
        self.pointer.click()
        self.editor_box("editor-close-button", pid, window, before, True,
                        "the close button asks as well")
        self.editor_running(pid, "the close button did not close it yet")

        # Y: save it; there is no file yet, so it asks for a name first
        since = len(self.log_text())
        self.monitor.cmd("sendkey y")
        time.sleep(0.5)
        self.type_text("notes")        # after the "~/" it offers
        self.monitor.cmd("sendkey ret")
        if not self.editor_ended(pid, "Y, then Save as \"notes\": saved and "
                                 "closed", since):
            return

        # the File Explorer opens the file in the editor
        def open_from_explorer():
            explorer = self.open_explorer()
            self.pointer.move_to(explorer_entry(explorer, EDITOR_NOTE_ROW))
            self.pointer.double_click()
        pid, window = self.start_editor(open_from_explorer,
                                        "the File Explorer")
        if pid is None:
            return
        self.check("[UTEXTEDIT] Spawned PID=%s for %s" % (pid, EDITOR_FILE)
                   in self.log_text(),
                   "editor: the File Explorer passed %s" % EDITOR_FILE)
        self.monitor.cmd("sendkey end")
        self.type_text(" +more")
        self.monitor.cmd("sendkey ctrl-s")
        time.sleep(1.0)
        since = len(self.log_text())
        self.monitor.cmd("sendkey esc")
        if not self.editor_ended(pid, "after Ctrl+S, Esc closes without "
                                 "asking", since):
            return

        # N discards the changes
        pid, window = self.editor_from_menu()
        if pid is None:
            return
        box = window.console_rows(*EDITOR_BOX_ROWS)
        self.type_text("scratch")
        time.sleep(1.0)
        before = self.screendump("editor-scratch").logical_area(box)
        self.pointer.home()
        self.pointer.move_to(window.close_button())
        self.pointer.click()
        self.editor_box("editor-discard", pid, window, before, True,
                        "the close button asks about the scratch text")
        since = len(self.log_text())
        self.monitor.cmd("sendkey n")
        self.editor_ended(pid, "N discards the text and closes", since)

        # a program cannot be saved over
        pid, window = self.editor_from_menu()
        if pid is None:
            return
        status = window.console_rows(*EDITOR_STATUS_ROWS)
        self.type_text("x")
        self.monitor.cmd("sendkey ctrl-shift-s")
        time.sleep(0.5)
        self.monitor.cmd("sendkey backspace")
        self.monitor.cmd("sendkey backspace")
        self.type_text("/UTERM.ELF")
        self.monitor.cmd("sendkey ret")

        def no_error(image):
            if self.editor_exited(pid):
                return "UTEXTEDIT.ELF (PID=%s) has exited" % pid
            red = reddish_pixels(image.logical_area(status))
            return None if red > 20 else "no error in the status line"

        issue, seconds = self.watch_screen("editor-readonly", no_error,
                                           WINDOW_TIMEOUT)
        self.check(issue is None, "editor: saving as UTERM.ELF shows an error",
                   "editor-readonly.png, %s" % (issue or "%.1f s" % seconds))
        self.editor_running(pid, "the refused save keeps the document open")
        since = len(self.log_text())
        self.monitor.cmd("sendkey esc")
        time.sleep(0.5)
        self.monitor.cmd("sendkey n")
        self.editor_ended(pid, "then Esc and N close it", since)
        self.editor_features()
        self.check(True, "editor: done", "%.0f s" % (time.monotonic() - start))

    def editor_features(self):
        """Selection, clipboard, undo, find and the mouse, then a file of
        about 100 KB; check_editor_files reads both files on the host."""
        pid, window = self.editor_from_menu()
        if pid is None:
            return

        def cell(row, col):
            return (window.x + 13 + 8 * col, window.y + CLIENT_TOP + 15 + 15 * row)

        keys = ["ctrl-a", "ctrl-c", "ctrl-end", "ret", "ctrl-v",  # copy all
                None, "ctrl-z", "ctrl-y", "ctrl-z",                # undo XYZ
                "ctrl-f", None, "ret", None,                       # find beta
                "ctrl-g", "delete"]                                # the next one
        texts = iter(["XYZ", "beta", "BETA"])
        self.type_text("alpha beta gamma\nsecond line")
        for key in keys:
            if key is None:
                self.type_text(next(texts))
            else:
                self.monitor.cmd("sendkey %s" % key)
            time.sleep(0.1)

        # the mouse: a drag over "second" on the second row selects it
        body = window.console_rows(2, 6)
        self.pointer.home()
        self.pointer.move_to(cell(3, 2))
        self.pointer.press()
        self.pointer.move_to(cell(3, 8))
        self.pointer.release()

        def selected(image):
            area = image.logical_area(body)
            count = sum(1 for i in range(0, len(area), 3)
                        if tuple(area[i:i + 3]) == EDITOR_SELECTED_RGB)
            return None if count > 50 else "no selected cells (%d)" % count

        issue, seconds = self.watch_screen("editor-drag", selected, WINDOW_TIMEOUT)
        self.check(issue is None, "editor: a mouse drag selects text",
                   "editor-drag.png, %s" % (issue or "%.1f s" % seconds))
        self.type_text("2nd")
        self.monitor.cmd("sendkey ctrl-s")
        time.sleep(0.5)
        self.type_text("features")
        self.monitor.cmd("sendkey ret")
        time.sleep(1.0)

        # a file over the old 8 KB limit
        self.monitor.cmd("sendkey ctrl-o")  # offers the document's own path
        time.sleep(0.5)
        for _ in EDITOR_FEATURES_FILE:
            self.monitor.cmd("sendkey backspace 20")
            time.sleep(0.055)
        self.type_text(EDITOR_BIG_FILE + "\n")
        time.sleep(1.5)
        self.monitor.cmd("sendkey ctrl-end")
        self.type_text("END")
        self.monitor.cmd("sendkey ctrl-s")
        time.sleep(1.5)
        since = len(self.log_text())
        self.monitor.cmd("sendkey esc")
        self.editor_ended(pid, "the features document and the large file "
                          "are saved: Esc closes without asking", since)

    def check_editor_files(self):
        """What the editor test left on the disk, read on the host."""
        result = mkgemfs("cat", self.disks["data"], EDITOR_FILE)
        self.check(result.returncode == 0 and result.stdout == EDITOR_SAVED,
                   "disk: %s holds the text typed, saved, reopened and saved "
                   "again" % EDITOR_FILE, repr(result.stdout[:60]))
        uterm = os.path.join(os.path.dirname(self.args.image),
                             "uterm_image.bin")
        with open(uterm, "rb") as f:
            expected = f.read()
        result = mkgemfs("cat", self.disks["data"], "/UTERM.ELF")
        self.check(result.returncode == 0 and result.stdout == expected,
                   "disk: UTERM.ELF is still the program from the kernel")
        result = mkgemfs("ls", self.disks["data"], EXPLORER_HOME)
        names = {line.split(maxsplit=3)[3] for line in result.stdout.decode().splitlines()}
        self.check(result.returncode == 0 and
                   names == {"notes.txt", "features.txt", "Projects/"},
                   "disk: Home contains the folder and the documents",
                   ", ".join(sorted(names)))
        for path, saved in [(EDITOR_FEATURES_FILE, EDITOR_FEATURES_SAVED),
                            (EDITOR_BIG_FILE, EDITOR_BIG_TEXT + b"END")]:
            result = mkgemfs("cat", self.disks["data"], path)
            self.check(result.returncode == 0 and result.stdout == saved,
                       "disk: %s holds what the editor made of it" % path,
                       "%d bytes, ends %r" % (len(result.stdout), result.stdout[-30:]))

    def explorer_scroll(self):
        """Browse a full directory with the keyboard and the scrollbar."""
        window = self.open_explorer()
        self.pointer.move_to(explorer_entry(window, 0))
        self.pointer.double_click()
        self.pointer.move_to((SCREEN_SIZE[0] // UI_SCALE - 20, 45))

        y = explorer_list_y(window)
        # Client height is window height minus 28 px. Toolbar, column header
        # and footer overhead are 32, 25 and 24 px respectively.
        row_height = 28 if REDESIGN_UI else EXPLORER_ROW_HEIGHT
        commands = 44 if REDESIGN_UI else 32
        footer = 28 if REDESIGN_UI else 24
        rows = (window.h - WINDOW_OVERHEAD - commands - 25 - footer) // row_height
        bottom = y + rows * row_height
        rail = window.x + window.w - (9 if REDESIGN_UI else 8)
        name = window.x + (172 if REDESIGN_UI else 38)
        first_name = (name, y + 2, name + 170, y + 21)
        thumb_ink = (0x8a, 0x85, 0x7b) if REDESIGN_UI else FRAME_RGB

        def top_thumb(image):
            if image.logical_rgb((rail, y + 6)) != thumb_ink:
                return "the directory has not appeared"
            return None

        issue, _ = self.watch_screen("explorer-large-folder", top_thumb,
                                     self.args.app_timeout)
        if not self.check(issue is None, "explorer: the large folder has a scrollbar",
                          issue or ""):
            return
        image = self.screendump("explorer-large-folder", save=False)
        column_x = window.x + window.w - (156 if REDESIGN_UI else 127)
        type_end = (window.x + window.w - 80) if REDESIGN_UI else rail - 10
        first_type = image.logical_area((column_x, y + 2, type_end, y + 21))
        second_type = image.logical_area((column_x, y + row_height + 2, type_end, y + row_height + 21))
        self.check(first_type == second_type,
                   "explorer: a long name stays inside the Name column")

        baseline = image.logical_area(first_name)
        self.monitor.cmd("sendkey pgdn")
        issue, _ = self.watch_screen(
            "explorer-page-down",
            lambda image: None if image.logical_area(first_name) != baseline
            and image.logical_rgb((rail, y + 6)) != thumb_ink
            else "Page Down has not advanced to the next page",
            self.args.app_timeout,
        )
        self.check(issue is None, "explorer: Page Down advances the list", issue or "")
        self.monitor.cmd("sendkey home")
        issue, _ = self.watch_screen("explorer-home", top_thumb,
                                     self.args.app_timeout)
        if not self.check(issue is None, "explorer: Home returns to the first row",
                          issue or ""):
            return

        self.pointer.move_to((rail, y + 6))
        self.pointer.press()
        self.pointer.move_to((rail, bottom - 2))
        self.pointer.release()
        icon_x = window.x + (148 if REDESIGN_UI else 11)
        icon = (icon_x, bottom - 21, icon_x + 18, bottom - 4)
        issue, _ = self.watch_screen(
            "explorer-last-page",
            lambda image: None if image.logical_rgb((rail + 1, bottom - 12)) == thumb_ink
            and any(value < 70 for value in image.logical_area(icon))
            else "the last page has not appeared",
            self.args.app_timeout,
        )
        if not self.check(issue is None, "explorer: dragging the thumb reaches the last page",
                          issue or ""):
            return

        def open_last():
            self.pointer.move_to(explorer_entry(window, rows - 1))
            self.pointer.double_click()

        pid, _ = self.start_editor(open_last, "the last row")
        if pid is not None:
            self.check("[UTEXTEDIT] Spawned PID=%s for %s" % (pid, EXPLORER_LAST_FILE)
                       in self.log_text(), "explorer: the last of 110 files opens")
            since = len(self.log_text())
            self.monitor.cmd("sendkey esc")
            self.editor_ended(pid, "the last file closes", since)

    # -- Explorer name operations --------------------------------------------
    def explorer_screen(self, shot, what, probe):
        issue, _ = self.watch_screen(shot, lambda image: None if probe(image)
                                     else what, self.args.app_timeout)
        if not self.check(issue is None, "explorer: " + what, issue or shot + ".png"):
            raise SmokeError(what)

    def explorer_name_screen(self, window, shot, what, editing=True,
                             error=False, prefilled=False):
        # Toolbar name field and the error line on the footer.
        if REDESIGN_UI:
            field = (window.x + 111, window.y + CLIENT_TOP + 3)
            selection = (window.x + 105, window.y + CLIENT_TOP + 7)
            inactive = (0x8a, 0x85, 0x7b)
        else:
            field = (window.x + 98, window.y + 31)
            selection = (field[0] + 6, field[1] + 3)
            inactive = PAPER_RGB
        footer = (window.x + 1, window.y + window.h - 18)

        def probe(image):
            return (image.logical_rgb(field) == (ACCENT_RGB if editing else inactive)
                    and (image.logical_rgb(footer) == ERROR_RGB) == error
                    and (not prefilled or image.logical_rgb(selection) == SELECTION_RGB))

        self.explorer_screen(shot, what, probe)

    def explorer_new_folder(self, window):
        self.explorer_context_action(explorer_entry(window, 3), 2, 0, "context-new-folder")

    def explorer_select_row(self, window, row):
        self.pointer.move_to(explorer_entry(window, row))
        self.pointer.click()

    def explorer_context(self, point, items, shot):
        context_re = re.compile(r"\[MENU\] Context " + Window.GEOMETRY)
        since = len(self.log_text())
        self.pointer.move_to(point)
        self.pointer.click(2)
        match = self.wait_for(lambda text: context_re.search(text, since),
                              self.args.app_timeout)
        if not match:
            raise SmokeError("right click did not open the system menu")
        menu = Window.parse(match)
        width, height = (size // UI_SCALE for size in SCREEN_SIZE)
        top = 0 if REDESIGN_UI else 28
        area = Window(0, top, width, height - top - DOCK_HEIGHT)
        if not self.check(menu.inside(area) and menu.h == 2 + (28 if REDESIGN_UI else 24) * items,
                          "explorer: the system menu fits and offers the expected rows"):
            raise SmokeError("context menu geometry is wrong")
        self.explorer_screen(shot, "the context menu is drawn", lambda image:
                             image.logical_rgb((menu.x + 24, menu.y)) == FRAME_RGB)
        return menu

    def explorer_context_action(self, point, items, row, shot):
        menu = self.explorer_context(point, items, shot)
        self.pointer.move_to((menu.x + 40, menu.y + (15 + 28 * row if REDESIGN_UI else 13 + 24 * row)))
        self.pointer.click()

    def explorer_enter_work(self, window):
        # Home's first entry was seeded as Work. A rename keeps its slot.
        self.explorer_select_row(window, 0)
        self.monitor.cmd("sendkey ret")
        self.wait_explorer_path(RENAME_DIR)
        self.check(True, "explorer: the renamed folder opens")

    def explorer_names(self):
        window = self.open_explorer()
        log = self.log_text()
        explorer_pid = re.search(r"\[PROC\] Spawned PID=(\d+) EXPLORER\.ELF\b", log)
        self.check(explorer_pid is not None
                   and "[WINDOW] Opened PID=%s " % explorer_pid.group(1) in log,
                   "explorer: EXPLORER.ELF owns its window in Ring 3")
        if REDESIGN_UI:
            path_end = (window.x + window.w - 125, window.y + CLIENT_TOP + 22)
            selector = (window.x + window.w - 27, window.y + CLIENT_TOP + 25)
            chrome = (0xeb, 0xe8, 0xe1)
        else:
            path_end = (window.x + window.w - 83, window.y + 31)
            selector = (window.x + window.w - 42, window.y + 31)
            chrome = (0xbf, 0xbb, 0xb0)
        self.explorer_screen(
            "home-toolbar", "the path and toolbar action have separate space",
            lambda image: image.logical_rgb(path_end) == PAPER_RGB and
                          image.logical_rgb(selector) == chrome)
        blank = explorer_entry(window, 3)
        menu = self.explorer_context(blank, 2, "context-empty")
        since = len(self.log_text())
        self.explorer_up(window)
        self.explorer_screen("context-dismissed", "an outside click only dismisses the menu",
                             lambda image: image.logical_rgb((menu.x + 24, menu.y)) == PAPER_RGB)
        opened_root = re.compile(r"\[EXPLORER\] Opened /\r?\n")
        navigated = self.wait_for(lambda text: opened_root.search(text, since), 0.75)
        self.check(not navigated, "explorer: the dismissed menu leaves Home open")
        self.explorer_new_folder(window)
        self.explorer_name_screen(window, "new-folder", "right-click New Folder shows the input")
        self.type_text("cancelled")
        self.monitor.cmd("sendkey esc")
        self.explorer_name_screen(window, "cancel-create", "Escape cancels creation",
                                  editing=False)

        self.explorer_new_folder(window)
        self.monitor.cmd("sendkey ret")
        self.explorer_name_screen(window, "empty-name", "an empty name is rejected", error=True)
        self.type_text("bad/name")
        self.explorer_name_screen(window, "edit-invalid", "editing clears the error")
        self.monitor.cmd("sendkey ret")
        self.explorer_name_screen(window, "invalid-name", "a slash is rejected", error=True)
        self.monitor.cmd("sendkey ctrl-a")
        self.type_text("w" * 56)
        self.explorer_name_screen(window, "edit-long", "the long name can be edited")
        self.monitor.cmd("sendkey ret")
        self.explorer_name_screen(window, "long-name", "56 letters are rejected", error=True)
        self.monitor.cmd("sendkey ctrl-a")
        self.type_text("w" * 54 + "ą")
        self.monitor.cmd("sendkey ret")
        self.explorer_name_screen(window, "utf8-long-name", "56 UTF-8 bytes are rejected",
                                  error=True)
        self.monitor.cmd("sendkey ctrl-a")
        self.type_text("Work")
        self.explorer_name_screen(window, "edit-taken", "the same field accepts a correction")
        self.monitor.cmd("sendkey ret")
        self.explorer_name_screen(window, "existing-folder", "an existing folder name is rejected",
                                  error=True)
        self.monitor.cmd("sendkey ctrl-a")
        self.type_text("New Notes")
        self.pointer.move_to((window.x + window.w - 96, window.y + CLIENT_TOP + 15))
        self.pointer.click()  # OK also submits the same prompt.
        self.explorer_name_screen(window, "created-folder", "a named folder is created",
                                  editing=False)
        _, y = explorer_entry(window, 1)  # Home initially contained only Work.
        icon_x = window.x + (148 if REDESIGN_UI else 11)
        icon = (icon_x, y - 8, icon_x + 18, y + 8)
        self.explorer_screen("created-row", "the new folder appears without input",
                             lambda image: any(c < 70 for c in image.logical_area(icon)))

        self.explorer_context_action(explorer_entry(window, 0), 4, 1, "context-folder")
        self.explorer_name_screen(window, "rename-folder", "right-click Rename prefills the folder name",
                                  prefilled=True)
        self.type_text(RENAME_FOLDER)
        self.monitor.cmd("sendkey ret")
        self.explorer_name_screen(window, "renamed-folder", "Enter renames the folder",
                                  editing=False)
        y = explorer_list_y(window)
        first_icon = (icon_x, y + 4, icon_x + 18, y + 20)
        self.explorer_screen("renamed-row", "the renamed folder appears without input",
                             lambda image: any(c < 70 for c in image.logical_area(first_icon)))
        self.explorer_enter_work(window)
        self.explorer_context_action(explorer_entry(window, 0), 4, 1, "context-file")
        self.explorer_name_screen(window, "rename-file", "right-click Rename prefills the file name",
                                  prefilled=True)
        self.type_text("taken.txt\n")
        self.explorer_name_screen(window, "rename-collision", "a rename cannot replace another file",
                                  error=True)
        self.monitor.cmd("sendkey ctrl-a")
        self.type_text("xinal notes.txt")
        self.monitor.cmd("sendkey home")
        self.monitor.cmd("sendkey delete")
        self.type_text("f\n")
        self.explorer_name_screen(window, "renamed-file", "the corrected file name is saved",
                                  editing=False)
        self.explorer_file_operations(window)

    def explorer_logged(self, what, path, timeout=None):
        line = re.compile(r"\[EXPLORER\] %s %s\r?\n" % (what, re.escape(path)))
        return self.wait_for(lambda text: line.search(text),
                             self.args.app_timeout if timeout is None else timeout)

    def explorer_confirm_screen(self, window, shot, what):
        toolbar = (window.x + 2, window.y + CLIENT_TOP, window.x + window.w - 2,
                   window.y + CLIENT_TOP + (32 if REDESIGN_UI else 23))
        self.explorer_screen(shot, what, lambda image:
                             reddish_pixels(image.logical_area(toolbar)) > 20)

    def explorer_file_operations(self, window):
        """Copy and Paste with the keyboard and the menu, Delete with its
        question (Esc cancels, Enter and the Delete button confirm), and a
        new text file that opens in the editor."""
        # in My Work: final notes.txt (row 0), taken.txt (row 1)
        self.explorer_select_row(window, 0)
        self.monitor.cmd("sendkey ctrl-c")
        self.monitor.cmd("sendkey ctrl-v")
        copy = RENAME_DIR + "/final notes copy.txt"
        self.check(bool(self.explorer_logged("Pasted", copy)),
                   "explorer: Ctrl+C, Ctrl+V pastes a copy beside the file")

        self.explorer_select_row(window, 2)
        self.monitor.cmd("sendkey delete")
        self.explorer_confirm_screen(window, "delete-question", "Delete asks first")
        self.monitor.cmd("sendkey esc")
        self.check(not self.explorer_logged("Deleted", copy, timeout=0.75),
                   "explorer: Escape keeps the file")
        self.monitor.cmd("sendkey delete")
        self.explorer_confirm_screen(window, "delete-again", "Delete asks again")
        self.monitor.cmd("sendkey ret")
        self.check(bool(self.explorer_logged("Deleted", copy)),
                   "explorer: Enter deletes the file")

        # Home: My Work (row 0), New Notes (row 1)
        self.explorer_up(window)
        self.wait_explorer_path(EXPLORER_HOME)
        self.explorer_context_action(explorer_entry(window, 0), 4, 2, "context-copy")
        self.explorer_context_action(explorer_entry(window, 3), 3, 2, "context-paste")
        folder_copy = EXPLORER_HOME + "/My Work copy"
        self.check(bool(self.explorer_logged("Pasted", folder_copy)),
                   "explorer: the menu pastes a copy of the folder")
        self.explorer_context_action(explorer_entry(window, 2), 4, 3, "context-delete")
        self.explorer_confirm_screen(window, "delete-folder", "deleting a folder asks first")
        self.pointer.move_to((window.x + window.w - (105 if REDESIGN_UI else 130), window.y + CLIENT_TOP + 15))
        self.pointer.click()  # the Delete button
        self.check(bool(self.explorer_logged("Deleted", folder_copy)),
                   "explorer: the Delete button deletes the folder and its files")

        start_re = re.compile(r"\[UTEXTEDIT\] Spawned PID=(\d+) for " +
                              re.escape(NEW_TEXT_FILE))
        since = len(self.log_text())
        self.explorer_context_action(explorer_entry(window, 3), 3, 1, "context-new-text")
        self.explorer_name_screen(window, "new-text", "New Text File suggests a name",
                                  prefilled=True)
        self.monitor.cmd("sendkey ret")
        started = self.wait_for(lambda text: start_re.search(text, since),
                                self.args.app_timeout)
        if not self.check(bool(started) and bool(self.explorer_logged("Created", NEW_TEXT_FILE)),
                          "explorer: the new text file opens in the editor"):
            raise SmokeError("the new text file did not open")
        pid = started.group(1)
        self.monitor.cmd("sendkey esc")  # nothing typed: the editor just closes
        if not self.wait_for(lambda text: "[PROC] Reaped PID=%s exit=0" % pid in text,
                             self.args.app_timeout):
            raise SmokeError("the editor of the new file did not close")

    def explorer_names_reboot(self):
        self.check("[PROC] Programs on GemFS: 0 seeded, 4 up to date" in self.log_text(),
                   "explorer: reboot kept the built-in programs")
        window = self.open_explorer()
        self.explorer_enter_work(window)
        start_re = re.compile(r"\[UTEXTEDIT\] Spawned PID=\d+ for " + re.escape(RENAME_FILE))
        since = len(self.log_text())
        self.explorer_select_row(window, 0)
        time.sleep(1.0)
        self.explorer_select_row(window, 0)
        self.check(not self.wait_for(lambda text: start_re.search(text, since), 0.75),
                   "explorer: two separate clicks only select the file")

        def open_file():
            self.pointer.move_to(explorer_entry(window, 0))
            self.pointer.double_click()

        pid, _ = self.start_editor(open_file, "renamed file after reboot")
        if pid is not None:
            self.check("[UTEXTEDIT] Spawned PID=%s for %s" % (pid, RENAME_FILE)
                       in self.log_text(), "explorer: the editor gets the renamed path")
            since = len(self.log_text())
            self.monitor.cmd("sendkey esc")
            self.editor_ended(pid, "the renamed file closes", since)

    def check_explorer_names(self):
        disk = self.disks["data"]
        root = {"Home/", "ABOUT.ELF", "UTERM.ELF", "USRSMOKE.ELF", "UTEXTEDIT.ELF"}
        if "[BOOTLOG] Saved /Boot log.txt" in self.log_text():
            root.add("Boot log.txt")
        for path, entries in [("/", root),
                              (EXPLORER_HOME, {"My Work/", "New Notes/", "New Text.txt"}),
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
        self.launch_menu("versions", *VERSIONS_MENU)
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
        self.launch_menu("hello", *HELLO_MENU)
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
                "r", r"\[VERSIONS\] Floppy: No disk in drive A\.",
                "packages: R with an empty drive says there is no disk")
            self.check("[VERSIONS] CD: No CD in the drive." in
                       self.log_text()[since:] and
                       "[VERSIONS] USB: No USB stick." in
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
        self.pointer.home()
        self.pointer.move_to(START_BUTTON if REDESIGN_UI else MENU_GEMOS)
        self.pointer.click()
        time.sleep(0.4)
        self.pointer.move_to(start_position(364, 405) if REDESIGN_UI else menu_item(60, 1))
        start = time.monotonic()
        try:
            # the menu acts on the press; the button is never released
            self.monitor.cmd("mouse_button 1")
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
                middle = image.logical_area((width // 2 - 150, height // 2 - 12,
                                             width // 2 + 150, height // 2 + 12))
                white = sum(1 for i in range(0, len(middle), 3)
                            if min(middle[i:i + 3]) > 200)
                if corner != (0, 0, 0):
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
                self.low_depth_theme()
            old_system = self.args.upgrade_from and boot == 1
            if self.args.upgrade_from and boot == 2:
                self.check_upgraded()
            if not (self.args.selftest or self.args.stress or
                    self.args.editor or self.args.explorer or
                    self.args.packages or self.args.install or old_system):
                self.cursor_frames()
                self.clock()
                self.menu_hover_frames()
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
                for name, menu, item, updates_itself in APPS:
                    self.run_app(name, menu, item, updates_itself)
                    time.sleep(0.5)
                self.partial_frames()
                self.windows()
                self.window_resize()
                self.console_grid()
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
