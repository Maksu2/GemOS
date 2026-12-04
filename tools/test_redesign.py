#!/usr/bin/env python3
"""Exercise the GemOS 1.1 shell through mouse and PS/2 keyboard in QEMU."""

import argparse
from pathlib import Path
import re

import smoke
from test_usb_files import UsbTest, make_stick, options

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

    def crowded_taskbar(self, first):
        def bright_pixels(image, area):
            data = image.logical_area(area)
            return sum(min(data[p:p + 3]) >= 130 for p in range(0, len(data), 3))

        self.pointer.move_to((782, 480))
        normal = self.screendump("taskbar-with-title")
        self.require(bright_pixels(normal, (86, 567, 145, 585)) > 12,
                     "the wide Files button has a title")

        extras = []
        for _ in range(7):
            since = len(self.log_text())
            self.click_at(START)
            self.click_at((65, 217))
            self.wait_line("[APP] Opening: Files", since)
            extras.append(self.app_window("Files", since))
        self.pointer.move_to((782, 480))
        crowded = self.screendump("taskbar-icons-only")
        self.require(bright_pixels(crowded, (68, 567, 86, 585)) >= 8 and
                     bright_pixels(crowded, (90, 567, 98, 585)) == 0,
                     "the narrow Files button centers its icon and hides the title")
        since = len(self.log_text())
        self.click_at(FILES_PIN)
        self.screen_color("taskbar-selected-window", (first.x + 14, first.y + 3),
                          (0xeb, 0xe8, 0xe1), "the first narrow button focuses its own window")
        self.require("[WM] Minimize (Hide)" not in self.log_text()[since:],
                     "different windows have separate taskbar targets")

    def files_actions(self, files):
        client = (files.x + 1, files.y + 35)

        def at(x, y):
            return client[0] + x, client[1] + y

        full0, partial0, _ = self.frame_counts()
        self.pointer.move_to(at(files.w - 52, 18))
        self.screen_color("files-hover", at(files.w - 24, 27), (0xdc, 0xd8, 0xcf),
                          "the Files toolbar shows the hover control")
        full1, partial1, _ = self.frame_counts()
        self.require(full1 == full0 and partial1 > partial0, "Files hover is a partial frame")
        self.pointer.click()
        for letter in "album":
            self.key(letter)
        self.key("ret")
        disk = self.disks["data"]
        self.require(self.wait_for(lambda _: smoke.mkgemfs("ls", disk, "/Home/album").returncode == 0,
                                   self.args.app_timeout), "New folder creates a GemFS directory")

        since = len(self.log_text())
        self.pointer.move_to(at(195, 83))
        self.pointer.double_click()
        self.wait_line("[EXPLORER] Opened /Home/album", since)
        since = len(self.log_text())
        self.click_at(at(25, 16))
        self.wait_line("[EXPLORER] Opened /Home", since)
        since = len(self.log_text())
        self.click_at(at(36, 119))
        self.wait_line("[EXPLORER] Opened /", since)
        since = len(self.log_text())
        self.click_at(at(36, 89))
        self.wait_line("[EXPLORER] Opened /Home", since)

        since = len(self.log_text())
        self.click_at(at(46, 179))
        self.wait_line("[EXPLORER] USB root opened", since)
        since = len(self.log_text())
        self.pointer.move_to(at(195, 83))
        self.pointer.double_click()
        self.wait_line("[EXPLORER] USB folder opened", since)
        since = len(self.log_text())
        self.pointer.double_click()
        self.wait_line("[EXPLORER] USB folder opened", since)
        self.pointer.move_to((675, 160))
        self.screendump("files-usb")
        self.click_at(at(195, 83))
        self.key("ctrl-c")
        self.click_at(at(36, 89))
        since = len(self.log_text())
        self.key("ctrl-v")
        self.wait_line("[EXPLORER] Pasted /Home/Świt nad rzeką.bmp", since)

        row = at(195, 111)
        self.click_at(row)
        self.screen_color("files-selection", at(155, 102), (0xb4, 0x44, 0x1a),
                          "Files uses a rust selection")
        self.pointer.move_to(row)
        self.pointer.click(2)
        wallpaper = (row[0] + 30, row[1] + 71)
        self.pointer.move_to(wallpaper)
        self.screendump("files-context")
        since = len(self.log_text())
        self.pointer.click()
        self.wait_line("[WALLPAPER] Set and saved", since)
        self.pointer.move_to(row)
        self.pointer.click(2)
        since = len(self.log_text())
        self.click_at((row[0] + 30, row[1] + 42))
        self.wait_line("[PAINT] Opened BMP", since)

    def run_shell(self, files, crowded):
        self.prepare_disks()
        if files:
            stick = Path(self.out) / "stick.img"
            photo, _ = make_stick(stick, [])
            self.disks["stick"] = str(stick)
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
            files_window = self.app_window("Files", since)
            self.wait_line("[EXPLORER] Opened /Home", since)
            self.screen_color("files", (files_window.x + 14, files_window.y + 3), (0xeb, 0xe8, 0xe1),
                              "Files has the active title chrome")

            since = len(self.log_text())
            self.click_at(FILES_PIN)
            self.wait_line("[WM] Minimize (Hide)", since)
            self.screen_color("files-minimized", (files_window.x + 14, files_window.y + 3),
                              (0x24, 0x31, 0x3f), "active taskbar button minimizes Files")
            self.click_at(FILES_PIN)
            self.screen_color("files-restored", (files_window.x + 14, files_window.y + 3),
                              (0xeb, 0xe8, 0xe1), "taskbar restores Files")

            full, partial, _ = self.frame_counts()
            self.pointer.move_to((73, 573))
            self.pointer.move_to((209, 573))
            after, partial_after, _ = self.frame_counts()
            self.require(after == full and partial_after > partial,
                         "hover damages buttons without a full frame")

            if files:
                self.files_actions(files_window)
            if crowded:
                self.crowded_taskbar(files_window)

            self.click_at(START)
            self.start_panel()
            self.pointer.move_to((370, 509))
            self.pointer.press()
            self.require(self.qemu.wait(timeout=12) == 0, "Start shuts down the machine")
            self.require("[GemFS] Stopped: no more writes" in self.log_text(),
                         "shutdown drained GemFS")
        finally:
            self.stop_qemu()
        if files:
            disk = self.disks["data"]
            copied = smoke.mkgemfs("cat", disk, "/Home/Świt nad rzeką.bmp")
            self.require(copied.returncode == 0 and copied.stdout == photo,
                         "GemFS has the original BMP bytes")
            self.check_gemfs("after Files redesign operations")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--out", required=True)
    parser.add_argument("--files", action="store_true")
    parser.add_argument("--crowded", action="store_true")
    parser.add_argument("--bpp", type=int, choices=(16, 32), default=32)
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    test = ShellTest(options(args.out, args.image, args.bpp))
    try:
        test.run_shell(args.files, args.crowded)
    except (OSError, smoke.SmokeError) as err:
        print(f"REDESIGN: FAIL ({err})", flush=True)
        return 1
    print(f"REDESIGN: PASS ({len(test.results)} checks, {args.bpp} bpp)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
