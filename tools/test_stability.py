#!/usr/bin/env python3
"""Exercise responsive Files copy, cancellation and rollback with slow QEMU writes."""

import argparse
from pathlib import Path
import re
import time

import smoke
from test_photos import PhotoTest
from test_usb_files import make_stick, options

LOCAL = "Local.bin"
USB = "USB payload.bin"
COPY = "/Home/Local copy.bin"


class StabilityTest(PhotoTest):
    def select(self, window, row):
        self.pointer.move_to(smoke.explorer_entry(window, row))
        self.pointer.click()

    def begin_copy(self):
        since = len(self.log_text())
        self.key("ctrl-v")
        self.wait_line("[EXPLORER] Copy started", since)
        return since

    def resize_while_copying(self, window, since):
        self.pointer.move_to(window.maximize_button())
        start = time.monotonic()
        maximized = self.logged_frame("Maximized", self.pointer.click)
        elapsed = time.monotonic() - start
        self.require(maximized and elapsed < 2,
                     f"Files responded to maximize in {elapsed:.3f} s")
        self.require("[EXPLORER] Pasted" not in self.log_text()[since:],
                     "maximize was handled while data was still being copied")
        self.require(self.check_window_drawn("Files during copy", maximized, "files-copy-active"),
                     "Files painted its new frame while I/O was pending")
        return maximized

    def open_application(self, menu, item):
        self.pointer.move_to(menu)
        self.pointer.click()
        self.pointer.move_to(smoke.menu_item(menu[0], item))
        self.pointer.click()

    def cancel_copy(self, since, target):
        start = time.monotonic()
        self.key("esc")
        self.wait_line("[EXPLORER] Copy cancelled", since)
        print(f"Copy rollback acknowledged in {time.monotonic() - start:.3f} s", flush=True)
        self.require(smoke.mkgemfs("ls", self.disks["data"], target).returncode != 0,
                     f"cancel left no {target}")
        self.check_gemfs("after cancellation")

    def run_copy_test(self):
        self.prepare_disks()
        disk = self.disks["data"]
        stick = Path(self.out) / "slow-usb.img"
        self.disks["stick"] = str(stick)
        payload = smoke.random_bytes(384 * 1024, 0xc001)
        local = Path(self.out) / "payload.bin"
        local.write_bytes(payload)
        self.require(smoke.mkgemfs("mkdir", disk, "/Home").returncode == 0,
                     "created GemFS Home on the test disk")
        self.require(smoke.mkgemfs("put", disk, str(local), "/Home/" + LOCAL).returncode == 0,
                     "installed source file in GemFS")
        make_stick(stick, [(USB, "PAYLOAD.BIN", payload)])
        before = smoke.sha256(stick)

        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), "desktop opened with slowed IDE writes")
            self.wait_line("[BOOTLOG] Saved /Boot log.txt", 0)
            window = self.open_explorer()
            self.select(window, self.folder_row("/Home", LOCAL))
            self.key("ctrl-c")
            since = self.begin_copy()
            window = self.resize_while_copying(window, since)
            self.open_application(smoke.MENU_APPS, 1)
            self.wait_line("[APP] Opening: User Terminal", since)
            self.require("[EXPLORER] Pasted" not in self.log_text()[since:],
                         "the menu accepted a disk-backed launch while GemFS was busy")
            self.pointer.move_to(window.title_bar())
            self.pointer.click()
            self.cancel_copy(since, COPY)
            self.wait_line("[PROC] Spawned", self.log_text().find("[APP] Opening: User Terminal", since))

            # Bring Files to the front, then copy from FAT32 through OHCI.
            self.pointer.move_to((window.x + 98, window.y + 55))
            self.pointer.click()
            usb_start = len(self.log_text())
            self.key("ctrl-u")
            self.wait_line("[EXPLORER] USB root opened", usb_start)
            for _ in range(2):
                step = len(self.log_text())
                self.open_row(window, 0)
                self.wait_line("[EXPLORER] USB folder opened", step)
            self.select(window, 2)
            self.key("ctrl-c")
            self.key("ctrl-u")
            cancelled = self.begin_copy()
            self.cancel_copy(cancelled, "/Home/" + USB)
            start = time.monotonic()
            copied = self.begin_copy()
            self.require(self.wait_for(lambda t: "[EXPLORER] Pasted /Home/" + USB in t[copied:], 65),
                         "same USB copy completes after a retry")
            print(f"Throttled USB retry wall time: {time.monotonic() - start:.3f} s", flush=True)
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()

        for name in (LOCAL, USB):
            result = smoke.mkgemfs("cat", disk, "/Home/" + name)
            self.require(result.returncode == 0 and result.stdout == payload,
                         f"{name} matches the host payload")
        self.require(smoke.sha256(stick) == before, "FAT32 source unchanged")
        self.check_gemfs("after copied data is on disk")
        return all(ok for ok, _, _ in self.results)


class RenderTest(PhotoTest):
    def run_render_test(self):
        self.prepare_disks()
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), "render test reached the desktop")
            self.require("[GFX] BGA page flipping enabled" in self.log_text(),
                         "a hidden BGA page is available for full draws")
            window = self.open_explorer()
            self.pointer.move_to(window.maximize_button())
            self.require(self.logged_frame("Maximized", self.pointer.click), "Files fills the work area")
            self.pointer.move_to(smoke.MENU_GEMOS)
            cancel_pattern = re.compile(r"cancelled frames=([1-9][0-9]*)")
            for _ in range(16):
                self.monitor.cmd("mouse_button 1")
                self.monitor.cmd("mouse_button 0")
                time.sleep(0.08)
                self.monitor.cmd("sendkey esc 22")
                time.sleep(0.035)
            cancelled = cancel_pattern.search(self.log_text())
            print(f"UI replay observed {cancelled[1] if cancelled else 0} cancelled frames", flush=True)
            self.key("esc")
            self.pointer.move_to((70, 85))
            time.sleep(0.65)
            partial = self.screendump("after-aborted-render")
            full = self.full_frame_reference("after-aborted-render-full")
            self.require(self.same_as_full_frame(partial, full) == 0,
                         "the screen after rapid invalidations matches the full redraw pixel for pixel")
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()
        return all(ok for ok, _, _ in self.results)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--out", required=True)
    parser.add_argument("--bpp", type=int, choices=(16, 32), default=32)
    parser.add_argument("--render", action="store_true")
    args = parser.parse_args()
    resolution = (1920, 1080) if args.render else (800, 600)
    smoke.set_resolution(*resolution)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    config = options(args.out, args.image, args.bpp)
    if args.render:
        config.vga_mem = 16
        config.expect_log = ["Resolution: 1920x1080x32"]
        test = RenderTest(config)
        run = test.run_render_test
    else:
        config.slow_writes = 100
        test = StabilityTest(config)
        run = test.run_copy_test
    try:
        if not run():
            return 1
    except (smoke.SmokeError, OSError, ValueError) as exc:
        print(f"ERROR {exc}", flush=True)
        return 1
    mode = "render" if args.render else "copy"
    print(f"STABILITY: PASS ({len(test.results)} checks, {mode}, {args.bpp} bpp)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
