#!/usr/bin/env python3
"""The boot loader (boot/) in QEMU: machines it has to start on, and how an
update puts a new one on the disk (kernel/include/boot_layout.h).

  * a PC without a keyboard controller reaches the desktop,
  * A20 off at the start: the BIOS turns it on, or, when the BIOS cannot, the
    keyboard controller; and a disk whose sector 0 is not GemOS's own is left
    alone,
  * the text screen names every step before it starts,
  * with --old-image, a system disk of GemOS 1.1.0 or older: its loader starts
    this kernel, as after an update from a USB stick; the kernel puts its own
    loader next to the old one and switches to it, and the next start uses it;
    Shift, or a new loader that cannot be read, starts the old one; a disk on
    which that stopped half way, at any point, starts and is finished; write
    errors leave the old loader in charge.

The parts run side by side, each with its own disks and QEMU. Only the Python
standard library and nasm are used."""

import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import smoke
from test_usb_files import options

ROOT = Path(__file__).resolve().parents[1]
SECTOR = smoke.SECTOR
FIRST, SECOND = smoke.STAGE2_HOMES
STAGE2 = smoke.STAGE2_SECTORS
SPARE = 8000  # a sector of the boot area nothing uses

NEW = r"\[BOOT\] Loader revision (\d+) from sector %d, A20 %s\r?\n"
OLD = "[BOOT] Loader from before GemOS 1.1.1"
MOVED = "[BOOT] New loader in sector %d, used from the next start"
NOT_MOVED = "[BOOT] Loader not updated: "

# Sector 0 of a test disk: turns A20 off, with REFUSE takes away the BIOS
# function that turns it on, and starts the real sector 0, kept in SPARE.
A20_OFF = """
[BITS 16]
[ORG 0x0600]
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7A00
    mov si, 0x7C00
    mov di, 0x0600
    mov cx, 256
    cld
    rep movsw
    jmp 0:moved
moved:
    sti
    mov [drive], dl
    mov si, dap
    mov ah, 0x42
    int 0x13
    jc $
%ifdef REFUSE
    cli
    mov eax, [0x15 * 4]
    mov [int15_old], eax
    mov dword [0x15 * 4], int15
    sti
%endif
    in al, 0x92
    and al, 0xFC
    out 0x92, al
    mov dl, [drive]
    jmp 0:0x7C00
int15:
    cmp ax, 0x2401
    je .refuse
    jmp far [cs:int15_old]
.refuse:
    mov ah, 0x86
    push bp
    mov bp, sp
    or byte [bp + 6], 1
    pop bp
    iret
int15_old: dd 0
drive: db 0
align 4
dap: dw 16, 1, 0x7C00, 0
    dq SPARE
    times 446 - ($ - $$) db 0
"""


def boot_area(path):
    return bytearray(smoke.boot_area(path))


class LoaderTest(smoke.Smoke):
    def require(self, value, label, detail=""):
        if not self.check(bool(value), label, detail):
            raise smoke.SmokeError(label)
        return value

    # -- disks -------------------------------------------------------------------
    def disk(self, name, change=None):
        """A copy of the system disk; change(area) edits its boot area."""
        path = Path(self.out, name + ".img")
        smoke.copy_disk(self.args.image, path)
        if change:
            area = boot_area(path)
            change(area)
            with open(path, "r+b") as f:
                f.write(area)
        self.disks = {"boot": str(path), "data": str(path)}
        return path

    def old_loader(self, area):
        """The boot area right after an old system has installed this kernel:
        its own stage 1 and stage 2, and nothing in the second home."""
        area[:446] = self.old[:446]
        area[SECTOR:33 * SECTOR] = smoke.boot_sectors(self.old, FIRST, STAGE2)

    def updated(self, area):
        """... and after this kernel has moved to its own loader."""
        self.old_loader(area)
        area[:smoke.STAGE1_SIZE] = self.new[:smoke.STAGE1_SIZE]
        struct.pack_into("<4sII", area, smoke.LOADER_RECORD, b"GEML", SECOND, FIRST)
        area[SECOND * SECTOR:(SECOND + STAGE2) * SECTOR] = smoke.boot_sectors(self.new, FIRST, STAGE2)

    def other_version(self, area, lba):
        """A stage 2 that works like this one but is not the same."""
        area[(lba + STAGE2) * SECTOR - 1] ^= 0xFF  # its padding

    # -- boots ---------------------------------------------------------------------
    def start(self, name, lines, forbidden=(), desktop=False, prepare=None, **config):
        """One start up to the desktop, and until the disk worker has looked at
        the loader (the boot log comes after that in its queue)."""
        for option in ("qemu_args", "boot_write_fault"):
            setattr(self.args, option, config.get(option, [] if option == "qemu_args" else None))
        self.start_qemu("serial-%s.log" % name)
        try:
            if prepare:
                prepare(self)
            if not self.boot():
                self.save_diagnostics()
                raise smoke.SmokeError(name + ": no desktop")
            if desktop:
                self.require(self.desktop(), name + ": the desktop is drawn")
            self.require(self.wait_for(lambda log: re.search(r"\[BOOTLOG\] (Saved|Save skipped)", log), 20),
                         name + ": the disk worker is done")
            text = self.log_text()
            for line in lines:
                found = re.search(line, text) if line.startswith("\\") else line in text
                shown = line.replace(r"\d+", "N").replace("r?\\n", "").replace("\\", "")
                self.require(found, "%s: %s" % (name, shown))
            for line in forbidden:
                self.require(line not in text, "%s: no \"%s\"" % (name, line))
        finally:
            self.stop_qemu()
        return boot_area(self.disks["boot"])

    def screen_text(self):
        """The 80x25 text screen."""
        dump = self.monitor.cmd("xp /2000hx 0xb8000").decode(errors="replace")
        # the last 2000: the monitor also echoes the command, key by key
        cells = [int(v, 16) & 0xFF for v in re.findall(r" 0x([0-9a-f]{4})\b", dump)][-2000:]
        rows = [bytes(cells[i:i + 80]).decode("ascii", errors="replace").rstrip()
                for i in range(0, len(cells), 80)]
        return "\n".join(rows)

    def wait_screen(self, text, timeout=20):
        limit = time.monotonic() + timeout
        while text not in (screen := self.screen_text()):
            if time.monotonic() > limit:
                raise smoke.SmokeError("the text screen never showed %r:\n%s" % (text, screen))
            time.sleep(0.05)
        return screen

    # -- machines --------------------------------------------------------------------
    def new_disk(self):
        """This build's own disk already has its loader: nothing to write."""
        path = self.disk("new")
        before = boot_area(path)
        self.require(smoke.loader_record(before) == (FIRST, FIRST), "a new disk: stage 2 is in its first home")
        after = self.start("new", [NEW % (FIRST, "already on")], [MOVED[:19], NOT_MOVED])
        self.require(after == before, "new: the boot area is unchanged")

    def no_keyboard_controller(self):
        self.disk("no-kbc")
        self.start("no-kbc", [NEW % (FIRST, "already on")], desktop=True,
                   qemu_args=["-machine", "pc,i8042=off"])

    def a20_off(self):
        source = Path(self.out, "a20-off.asm")
        source.write_text(A20_OFF)
        for name, how, flags in (("a20-bios", "by the BIOS", []),
                                 ("a20-keyboard", "by the keyboard controller", ["-D", "REFUSE"])):
            stub = Path(self.out, name + ".bin")
            subprocess.run(["nasm", "-f", "bin", "-D", "SPARE=%d" % SPARE, *flags,
                            str(source), "-o", str(stub)], check=True)

            def install(area):
                area[SPARE * SECTOR:(SPARE + 1) * SECTOR] = area[:SECTOR]
                area[:446] = stub.read_bytes()
            path = self.disk(name, install)
            before = boot_area(path)
            after = self.start(name, [NEW % (FIRST, how), NOT_MOVED + "not a system disk"])
            self.require(after == before, name + ": the kernel leaves a foreign sector 0 alone")

    def step_names(self):
        def no_kernel(area):
            area[33 * SECTOR + 4] ^= 0xFF
        self.disk("steps", no_kernel)
        self.args.qemu_args, self.args.boot_write_fault = [], None
        self.start_qemu("serial-steps.log")
        try:
            screen = self.wait_screen("not a GemOS kernel!")
        finally:
            self.stop_qemu()
        lines = screen.splitlines()
        at = next(i for i, line in enumerate(lines) if "GemOS Boot..." in line)
        shown = lines[at:at + 6]
        print("\n".join("      | " + line for line in shown), flush=True)
        expected = [r".*GemOS Boot\.\.\.", "OK", r"GemOS Stage 2, revision \d+", "  A20: already on",
                    "  Memory map: OK", r"  Kernel: not a GemOS kernel!"]
        self.require(all(re.fullmatch(e, s) for e, s in zip(expected, shown)),
                     "the text screen names every step before it starts")

    # -- updates -------------------------------------------------------------------
    def hold_shift(self):
        """From SeaBIOS's prompt until after the loader has looked."""
        self.wait_screen("Press ESC")
        self.monitor.cmd("sendkey shift 9000")

    SHIFT = {"prepare": hold_shift, "qemu_args": ["-boot", "menu=on,splash-time=3000"]}

    def check_area(self, name, area, now, previous, first, second):
        """Sector 0 and both homes; first and second are what they must hold."""
        self.require(smoke.loader_record(area) == (now, previous),
                     "%s: sector 0 says stage 2 is in sector %d, before it in %d" % (name, now, previous),
                     "record %s" % (smoke.loader_record(area),))
        self.require(area[:smoke.LOADER_RECORD] == self.new[:smoke.LOADER_RECORD], name + ": sector 0 holds the new stage 1")
        self.require(area[smoke.STAGE1_SIZE:SECTOR] == self.new[smoke.STAGE1_SIZE:SECTOR],
                     name + ": the partition table is unchanged")
        for lba, contents in ((FIRST, first), (SECOND, second)):
            if contents is not None:
                self.require(smoke.boot_sectors(area, lba, STAGE2) == contents,
                             "%s: sectors %d-%d are as expected" % (name, lba, lba + STAGE2 - 1))
        self.require(smoke.boot_sectors(area, 33, SECOND - 33) == smoke.boot_sectors(self.new, 33, SECOND - 33),
                     name + ": the kernel is unchanged")

    def update(self):
        old, new = smoke.boot_sectors(self.old, FIRST, STAGE2), smoke.boot_sectors(self.new, FIRST, STAGE2)

        # the old loader starts the new kernel, which brings its own
        path = self.disk("update", self.old_loader)
        area = self.start("update", [OLD, MOVED % SECOND], [NOT_MOVED])
        self.check_area("update", area, SECOND, FIRST, old, new)
        self.check_gemfs("after the update")
        after = self.start("update-next", [NEW % (SECOND, "already on")], [MOVED[:19], NOT_MOVED])
        self.require(after == area, "update-next: the boot area is unchanged")

        # Shift: the loader before the update, and the disk stays as it is
        after = self.start("shift", [OLD], [MOVED[:19], NOT_MOVED], **self.SHIFT)
        self.require(after == area, "shift: the boot area is unchanged")

        # the new loader cannot be read: the one before it starts by itself
        config = Path(self.out, "unreadable.conf")
        config.write_text('[inject-error]\nevent = "read_aio"\nerrno = "5"\nsector = "%d"\n' % SECOND)
        after = self.start("unreadable", [OLD, NOT_MOVED + "disk error", "[BOOTLOG] Saved"],
                           boot_write_fault=str(config))
        self.check_area("unreadable", after, FIRST, FIRST, old, None)
        # ... and once the sectors read again, the update is done after all
        after = self.start("readable", [OLD, MOVED % SECOND], [NOT_MOVED])
        self.check_area("readable", after, SECOND, FIRST, old, new)

    def later_updates(self):
        old, new = smoke.boot_sectors(self.old, FIRST, STAGE2), smoke.boot_sectors(self.new, FIRST, STAGE2)

        # the update after that goes back to the first home
        def next_version(area):
            self.updated(area)
            self.other_version(area, SECOND)
        path = self.disk("second", next_version)
        other = smoke.boot_sectors(boot_area(path), SECOND, STAGE2)
        area = self.start("second", [NEW % (SECOND, "already on"), MOVED % FIRST], [NOT_MOVED])
        self.check_area("second", area, FIRST, SECOND, new, other)
        after = self.start("second-next", [NEW % (FIRST, "already on")], [MOVED[:19], NOT_MOVED])
        self.require(after == area, "second-next: the boot area is unchanged")

        # started with Shift, the old loader has shown that it works, the
        # other one has not: only that one may go
        path = self.disk("shift-update", next_version)
        area = self.start("shift-update", [OLD, MOVED % SECOND], [NOT_MOVED], **self.SHIFT)
        self.check_area("shift-update", area, SECOND, FIRST, old, new)

    def interrupted(self):
        """The power goes while the loader is replaced: whatever is on the disk
        then starts, and that start finishes the job."""
        old, new = smoke.boot_sectors(self.old, FIRST, STAGE2), smoke.boot_sectors(self.new, FIRST, STAGE2)
        junk = smoke.random_bytes(STAGE2 * SECTOR, 0x10AD)

        def half_written(area):
            self.old_loader(area)
            area[SECOND * SECTOR:(SECOND + 9) * SECTOR] = new[:9 * SECTOR]
            area[(SECOND + 9) * SECTOR:(SECOND + STAGE2) * SECTOR] = junk[9 * SECTOR:]

        def before_the_switch(area):
            self.old_loader(area)
            area[SECOND * SECTOR:(SECOND + STAGE2) * SECTOR] = new

        for name, change in (("cut-stage2", half_written), ("cut-switch", before_the_switch)):
            self.disk(name, change)
            area = self.start(name, [OLD, MOVED % SECOND], [NOT_MOVED])
            self.check_area(name, area, SECOND, FIRST, old, new)

        # the next update, cut in the middle of the first home
        def cut_later(area):
            self.updated(area)
            self.other_version(area, SECOND)
            area[SECTOR:(FIRST + STAGE2) * SECTOR] = junk
        path = self.disk("cut-later", cut_later)
        other = smoke.boot_sectors(boot_area(path), SECOND, STAGE2)
        area = self.start("cut-later", [NEW % (SECOND, "already on"), MOVED % FIRST], [NOT_MOVED])
        self.check_area("cut-later", area, FIRST, SECOND, new, other)

    def write_errors(self):
        """A disk that refuses a write keeps the loader it has."""
        old = smoke.boot_sectors(self.old, FIRST, STAGE2)
        for name, sector in (("bad-stage2", SECOND + 5), ("bad-sector0", 0)):
            path = self.disk(name, self.old_loader)
            before = boot_area(path)
            config = Path(self.out, name + ".conf")
            config.write_text('[inject-error]\nevent = "write_aio"\nerrno = "5"\nsector = "%d"\n' % sector)
            area = self.start(name, [OLD, NOT_MOVED + "disk error"], [MOVED[:19]],
                              boot_write_fault=str(config))
            self.require(area[:33 * SECTOR] == before[:33 * SECTOR] and
                         smoke.boot_sectors(area, FIRST, STAGE2) == old,
                         name + ": sector 0 and the old stage 2 are unchanged")

    def machines(self):
        self.new_disk()
        self.no_keyboard_controller()
        self.a20_off()
        self.step_names()

    def run_part(self, part):
        if Path(self.out).is_dir():
            shutil.rmtree(self.out)
        Path(self.out).mkdir(parents=True)
        self.new = boot_area(self.args.image)
        if self.args.old_image:
            self.old = boot_area(self.args.old_image)
            self.require(smoke.loader_record(self.old) is None, "--old-image has a loader from before GemOS 1.1.1")
        getattr(self, part)()


MACHINES = ("machines",)
UPDATES = ("update", "later_updates", "interrupted", "write_errors")


def run_parts(args):
    """Every part in a process of its own; their reports one after another."""
    parts = MACHINES + (UPDATES if args.old_image else ())

    def run(part):
        command = [sys.executable, __file__, "--part", part, "--image", args.image,
                   "--out", os.path.join(args.out, part)]
        if args.old_image:
            command += ["--old-image", args.old_image]
        return subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

    failed = []
    with ThreadPoolExecutor(min(len(parts), os.cpu_count() or 1)) as pool:
        for part, result in zip(parts, pool.map(run, parts)):
            print("== %s" % part)
            print(result.stdout.decode(errors="replace").rstrip(), flush=True)
            if result.returncode:
                failed.append(part)
    if failed:
        print("LOADER: FAIL (%s); artifacts in %s" % (", ".join(failed), args.out))
        return 1
    print("LOADER: PASS (%d parts%s); artifacts in %s" % (
        len(parts), "" if args.old_image else ", no --old-image: updates not tested", args.out))
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--image", default=str(ROOT / "build/gemos.img"))
    parser.add_argument("--old-image", metavar="IMAGE",
                        help="a system disk of GemOS 1.1.0 or older")
    parser.add_argument("--part", choices=MACHINES + UPDATES, help="only this part")
    parser.add_argument("--out", default=str(ROOT / "build/loader"))
    args = parser.parse_args()
    if not args.part:
        return run_parts(args)
    if args.part in UPDATES and not args.old_image:
        parser.error("--part %s needs --old-image" % args.part)
    smoke.set_resolution(800, 600)
    config = options(args.out, args.image, 32)
    config.old_image = args.old_image
    test = LoaderTest(config)
    try:
        test.run_part(args.part)
    except (smoke.SmokeError, OSError, subprocess.CalledProcessError) as exc:
        print("ERROR  %s" % exc, flush=True)
        return 1
    print("%d checks passed" % len(test.results), flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
