#!/usr/bin/env python3
"""Exercise the GemOS 1.1 shell through mouse and PS/2 keyboard in QEMU."""

import argparse
import re
import time

import smoke
from test_usb_files import UsbTest, options

START = (25, 578)
FILES_PIN = (73, 578)


class ShellTest(UsbTest):
    def click_at(self, point):
        self.pointer.move_to(point)
        self.pointer.click()

    def screen_color(self, name, point, color, explanation):
        issue, _ = self.watch_screen(
            name, lambda image: None if image.logical_rgb(point) == color else explanation, 8)
        self.require(issue is None, explanation)

    def start_panel(self):
        self.screen_color("start", (20, 118), (0xf3, 0xf1, 0xec), "Start panel opened")

    def start_closed(self):
        self.screen_color("desktop-after-start", (20, 118), (0x24, 0x31, 0x3f),
                          "Start panel closed")

    def app_window(self, executable, since):
        record = self.wait_for(lambda log: re.search(
            r"\[WINDOW\] Opened PID=(\d+) handle=\d+ " + smoke.Window.GEOMETRY,
            log[since:]), self.args.app_timeout)
        self.require(record, f"{executable} opened a window")
        return smoke.Window.parse(record)

    def run_shell(self):
        self.prepare_disks()
        self.start_qemu()
        try:
            self.require(self.boot(), "GemOS started")
            self.pointer.home()
            self.screen_color("desktop", (780, 10), (0x24, 0x31, 0x3f), "desktop reaches y=0")
            self.screen_color("desktop-taskbar", (795, 587), (0x16, 0x17, 0x1a),
                              "taskbar occupies the bottom strip")

            self.click_at(START)
            self.start_panel()
            self.key("esc")
            self.start_closed()
            self.key("ctrl-esc")
            self.start_panel()
            self.click_at((650, 200))
            self.start_closed()

            self.click_at(START)
            self.start_panel()
            for letter in "files":
                self.key(letter)
            since = len(self.log_text())
            self.key("ret")
            self.wait_line("[APP] Opening: Files", since)
            files = self.app_window("Files", since)
            self.wait_line("[EXPLORER] Opened /Home", since)
            self.screen_color("files", (files.x + 14, files.y + 3), (0xeb, 0xe8, 0xe1),
                              "Files has the active title chrome")

            since = len(self.log_text())
            self.click_at(FILES_PIN)
            self.wait_line("[WM] Minimize (Hide)", since)
            self.screen_color("files-minimized", (files.x + 14, files.y + 3),
                              (0x24, 0x31, 0x3f), "active taskbar button minimizes Files")
            self.click_at(FILES_PIN)
            self.screen_color("files-restored", (files.x + 14, files.y + 3),
                              (0xeb, 0xe8, 0xe1), "taskbar restores Files")

            full, partial, _ = self.frame_counts()
            self.pointer.move_to((73, 573))
            self.pointer.move_to((209, 573))
            after, partial_after, _ = self.frame_counts()
            self.require(after == full and partial_after > partial,
                         "hover damages buttons without a full frame")

            self.click_at(START)
            self.start_panel()
            self.pointer.move_to((370, 509))
            self.pointer.press()
            self.require(self.qemu.wait(timeout=12) == 0, "Start shuts down the machine")
            self.require("[GemFS] Stopped: no more writes" in self.log_text(),
                         "shutdown drained GemFS")
        finally:
            self.stop_qemu()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--out", required=True)
    parser.add_argument("--bpp", type=int, choices=(16, 32), default=32)
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    test = ShellTest(options(args.out, args.image, args.bpp))
    try:
        test.run_shell()
    except (OSError, smoke.SmokeError) as err:
        print(f"REDESIGN: FAIL ({err})", flush=True)
        return 1
    print(f"REDESIGN: PASS ({len(test.results)} checks, {args.bpp} bpp)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
