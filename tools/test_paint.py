#!/usr/bin/env python3
"""Two QEMU boots with Paint, a host BMP fixture and the Rust canvas probe."""

import argparse
from pathlib import Path
import re
import struct
import sys
import time

import smoke

PAINT_MENU = (smoke.MENU_APPS, smoke.menu_item(130, 5))
VIEW = (12, 110)
WHITE = (255, 255, 255)
BLACK = (0x19, 0x1A, 0x1B)
RED = (0x8E, 0x26, 0x2A)
GREEN = (0x38, 0x83, 0x4E)
BLUE = (0x28, 0x5F, 0xB1)
CUSTOM = (0x66, 0xAA, 0xCC)
PAINTED = "/Home/paint-test.bmp"
FIXTURE = "/Home/fixture.bmp"
ROUND_TRIP = "/Home/host-copy.bmp"
PROBE = "/Home/CANVASPROBE.ELF"


def fixture():
    """A host-created top-down BMP, with an odd width and row padding."""
    width, height = 9, 7
    pixels = [[(30 + x * 19, 45 + y * 22, 10 + (x + y) * 11)
               for x in range(width)] for y in range(height)]
    rows = b"".join(b"".join(bytes(rgb[::-1]) for rgb in row) + b"\0" for row in pixels)
    total = 54 + len(rows)
    header = struct.pack("<2sIII", b"BM", total, 0, 54)
    dib = struct.pack("<IiiHHIIiiII", 40, width, -height, 1, 24, 0,
                      len(rows), 0, 0, 0, 0)
    return header + dib + rows, pixels


def read_bitmap(contents):
    assert contents[:2] == b"BM"
    size, _, start = struct.unpack_from("<III", contents, 2)
    dib, width, height, planes, bpp, compression = struct.unpack_from("<IiiHHI", contents, 14)
    assert (size, start, dib, planes, bpp, compression) == (len(contents), 54, 40, 1, 24, 0)
    assert width > 0 and height > 0
    stride = (width * 3 + 3) & ~3
    assert len(contents) == start + stride * height
    rows = []
    for row in range(height - 1, -1, -1):
        at = start + row * stride
        rows.append([tuple(contents[i:i + 3][::-1]) for i in range(at, at + width * 3, 3)])
    return rows


class PaintTest(smoke.Smoke):
    def require(self, ok, label, detail=""):
        if not self.check(ok, label, detail):
            raise smoke.SmokeError(label)

    def disk_tool(self, *args):
        result = smoke.mkgemfs(*map(str, args))
        if result.returncode:
            raise smoke.SmokeError(result.stderr.decode(errors="replace"))
        return result.stdout

    def prepare(self):
        self.prepare_disks()
        disk = self.disks["data"]
        data, self.host_pixels = fixture()
        path = Path(self.out) / "fixture.bmp"
        path.write_bytes(data)
        self.disk_tool("mkdir", disk, "/Home")
        self.disk_tool("put", disk, path, FIXTURE)
        self.disk_tool("put", disk, self.args.probe, PROBE, "--system")

    def wait_line(self, label, start):
        line = self.wait_for(lambda t: label in t[start:], self.args.app_timeout)
        self.require(line, label)

    def click_client(self, window, x, y):
        self.pointer.move_to((window.x + 1 + x, window.y + smoke.CLIENT_TOP + y))
        self.pointer.click()

    def view_origin(self, window):
        x, y = (20, 61) if smoke.REDESIGN_UI else VIEW
        return window.x + 1 + x, window.y + smoke.CLIENT_TOP + y

    def drag(self, window, a, b):
        x, y = self.view_origin(window)
        point = lambda p: (x + p[0], y + p[1])
        self.pointer.move_to(point(a))
        self.pointer.press()
        self.pointer.move_to(point(b))
        self.pointer.release()

    def stroke(self, window, a, b=None):
        self.drag(window, a, a if b is None else b)

    def tool(self, window, index):
        self.click_client(window, *(207 + 34 * index, 19) if smoke.REDESIGN_UI
                          else (25 + 95 * index, 53))

    def color(self, window, index):
        self.click_client(window, *(510 + 25 * index, 19) if smoke.REDESIGN_UI
                          else (20 + 22 * index, 87))

    def wait_window(self, start, label):
        pattern = r"\[WINDOW\] Opened PID=\d+ handle=\d+ " + smoke.Window.GEOMETRY
        opened = self.wait_for(lambda t: re.search(pattern, t[start:]), self.args.app_timeout)
        self.require(opened is not None, label + " opens a window")
        window = smoke.Window.parse(opened)
        self.require(self.check_window_drawn(label, window, label.lower().replace(" ", "-")),
                     label + " is drawn")
        return window

    def open_paint(self):
        start = len(self.log_text())
        self.launch_menu("paint", *PAINT_MENU)
        self.wait_line("[PAINT] Ready", start)
        return self.wait_window(start, "Paint")

    def open_files_row(self, path, label, ready):
        disk = self.disks["data"]
        filesystem = smoke.load_mkgemfs().GemFS(disk)
        try:
            names = [entry[4] for entry in filesystem.entries(filesystem.resolve("/Home"))]
        finally:
            filesystem.close()
        row = names.index(path.rsplit("/", 1)[-1])
        files_window = self.open_explorer()
        start = len(self.log_text())
        self.pointer.move_to(smoke.explorer_entry(files_window, row))
        self.pointer.double_click()
        self.wait_line(ready, start)
        return self.wait_window(start, label)

    def close(self, window):
        start = len(self.log_text())
        self.pointer.move_to(window.close_button())
        self.pointer.click()
        reaped = self.wait_for(lambda t: re.search(r"\[PROC\] Reaped PID=\d+ exit=0",
                                                   t[start:]), self.args.app_timeout)
        self.require(reaped is not None, "window closes cleanly")

    def confirm_path(self, name, ready):
        start = len(self.log_text())
        self.monitor.cmd("sendkey ctrl-a")
        time.sleep(0.2)
        self.type_text(name)
        self.monitor.cmd("sendkey ret")
        self.wait_line(ready, start)

    def draw_and_save(self):
        paint = self.open_paint()
        self.stroke(paint, (10, 10), (30, 10))      # brush
        self.tool(paint, 1)
        self.stroke(paint, (20, 10))                # eraser
        self.tool(paint, 2)
        self.color(paint, 2)
        self.stroke(paint, (40, 20), (54, 34))      # line
        self.tool(paint, 3)
        self.color(paint, 0)
        self.stroke(paint, (70, 20), (108, 48))     # rectangle
        self.tool(paint, 5)
        self.color(paint, 5)
        self.stroke(paint, (80, 30))                # bucket
        self.tool(paint, 4)
        self.color(paint, 6 if smoke.REDESIGN_UI else 7)
        self.stroke(paint, (120, 20), (160, 50))    # ellipse
        self.click_client(paint, *(721, 19) if smoke.REDESIGN_UI else (310, 85))
        self.type_text("66aacc")
        self.monitor.cmd("sendkey ret")
        if smoke.REDESIGN_UI:
            self.click_client(paint, 449, 19)
            self.click_client(paint, 449, 78)
        else:
            self.click_client(paint, 504, 87)      # 3 px
        self.tool(paint, 2)
        self.stroke(paint, (30, 70), (50, 70))
        self.tool(paint, 0)
        self.stroke(paint, (175, 65))
        start = len(self.log_text())
        self.monitor.cmd("sendkey ctrl-z")
        self.wait_line("[PAINT] Undo", start)
        self.check_canvas_pixels(paint, "paint-drawn")

        self.click_client(paint, 114 if smoke.REDESIGN_UI else 183, 19)           # Save
        self.confirm_path("paint-test.bmp", "[PAINT] Saved BMP")
        self.close(paint)

    @staticmethod
    def sample_pixels():
        black = (0x12, 0x12, 0x12) if smoke.REDESIGN_UI else BLACK
        red, green, blue = ((0x9c, 0x2b, 0x23), (0x2f, 0x8a, 0x4a), (0x2b, 0x5c, 0x9a)) \
            if smoke.REDESIGN_UI else (RED, GREEN, BLUE)
        return {(10, 10): black, (20, 10): WHITE, (29, 10): black, (47, 27): red,
                (70, 30): black, (80, 30): green, (69, 30): WHITE,
                (140, 20): blue, (120, 35): blue, (140, 35): WHITE,
                (40, 69): CUSTOM, (40, 71): CUSTOM, (40, 72): WHITE, (175, 65): WHITE}

    def check_canvas_pixels(self, window, shot):
        self.pointer.move_to(window.title_bar())
        x0, y0 = self.view_origin(window)

        def problem(image):
            for (x, y), rgb in self.sample_pixels().items():
                got = image.logical_rgb((x0 + x, y0 + y))
                if got != rgb:
                    return f"({x},{y}): displayed {got}, expected {rgb}"
            return None

        issue, _ = self.watch_screen(shot, problem, smoke.WINDOW_TIMEOUT)
        self.require(issue is None, "tool pixels match the visible canvas", issue or shot + ".png")

    def round_trip_host_fixture(self):
        paint = self.open_paint()
        self.click_client(paint, 73 if smoke.REDESIGN_UI else 100, 19)           # Open
        self.confirm_path("fixture.bmp", "[PAINT] Opened BMP")
        if smoke.REDESIGN_UI:
            self.monitor.cmd("sendkey ctrl-shift-s")
        else:
            self.click_client(paint, 263, 19)       # Save As
        self.confirm_path("host-copy.bmp", "[PAINT] Saved BMP")
        self.click_client(paint, 30, 19)            # New
        corner = self.view_origin(paint)
        issue, _ = self.watch_screen(
            "paint-new", lambda image: None if image.logical_rgb(corner) == WHITE
            else "the host BMP is still visible", smoke.WINDOW_TIMEOUT)
        self.require(issue is None, "New opens a blank document", issue or "paint-new.png")
        self.close(paint)

    def probe_canvas(self):
        window = self.open_files_row(PROBE, "Canvas test", "[CANVAS] Timer event")
        start = len(self.log_text())
        self.pointer.move_to((window.x + 92, window.y + 65))
        self.monitor.cmd("sendkey left")
        before = self.log_text()
        self.require("[CANVAS] Pointer moved" in before or
                     self.wait_for(lambda t: "[CANVAS] Pointer moved" in t[start:],
                                   self.args.app_timeout),
                     "Rust SDK receives pointer motion")
        self.wait_line("[CANVAS] Key down and up share the extended scan code", start)
        x, y = window.x + 1, window.y + smoke.CLIENT_TOP

        def screen(image):
            if image.logical_rgb((x + 25, y + 26)) != (0xE0, 0x20, 0x30):
                return "dirty pixels were not presented"
            if image.logical_rgb((x, y)) != (0x20, 0x60, 0x40):
                return "a rejected update changed its first row"
            if image.logical_rgb((x + 3, y + 3)) != (0x20, 0x60, 0x40):
                return "pixels outside the dirty rectangle were submitted"
            text = image.logical_area((x + 9, y + 63, x + 121, y + 88))
            if smoke.all_color(text, (0x20, 0x60, 0x40)):
                return "system font did not reach the Rust pixel buffer"
            return None

        issue, _ = self.watch_screen("canvas-dirty", screen, smoke.WINDOW_TIMEOUT)
        self.require(issue is None, "only dirty pixels reached the window; system font visible",
                     issue or "canvas-dirty.png")
        for n in [16, 200]:
            line = re.search(r"\[CANVAS\] %dx\d+ 1200 presents in \d+ ms" % n, self.log_text())
            self.require(line is not None, "QEMU presentation timing captured",
                         line.group() if line else "")
        self.close(window)

    def run_test(self):
        self.prepare()
        disk = self.disks["data"]
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), "first boot reached desktop")
            self.draw_and_save()
            self.round_trip_host_fixture()
            self.probe_canvas()
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()
        saved = self.disk_tool("cat", disk, PAINTED)
        rows = read_bitmap(saved)
        width, height = (706, 358) if smoke.REDESIGN_UI else (596, 322)
        samples = self.sample_pixels()
        black, red, green, blue = (samples[point] for point in ((10, 10), (47, 27), (80, 30), (140, 20)))
        self.require((len(rows[0]), len(rows)) == (width, height), "saved BMP has document dimensions")
        self.require(all(rows[y][x] == rgb for (x, y), rgb in self.sample_pixels().items()),
                     "saved BMP matches all brush, eraser, shape, bucket and undo sample pixels")
        expected = [[WHITE] * width for _ in range(height)]
        for x in range(10, 31):
            if x != 20:
                expected[10][x] = black
        for step in range(15):
            expected[20 + step][40 + step] = red
        for y in range(20, 49):
            for x in range(70, 109):
                expected[y][x] = black if y in (20, 48) or x in (70, 108) else green
        for y in range(69, 72):
            expected[y][29:52] = [CUSTOM] * 23
        no_ellipse = all(rgb == expected[y][x] for y, row in enumerate(rows)
                         for x, rgb in enumerate(row) if not (120 <= x <= 160 and 20 <= y <= 50))
        ellipse = {(x, y) for y in range(20, 51) for x in range(120, 161)
                   if rows[y][x] == blue}
        self.require(no_ellipse and 85 < len(ellipse) < 125 and
                     all(rgb in (WHITE, blue) for row in rows[20:51] for rgb in row[120:161]) and
                     all((280 - x, y) in ellipse and (x, 70 - y) in ellipse for x, y in ellipse),
                     "whole BMP matches expected pixels outside the ellipse and its symmetric outline")
        copied = self.disk_tool("cat", disk, ROUND_TRIP)
        self.require(read_bitmap(copied) == self.host_pixels,
                     "all pixels from the host's top-down BMP survived Save As")

        self.start_qemu("serial-reboot.log")
        try:
            self.require(self.boot() and self.desktop(), "second boot reached desktop")
            paint = self.open_files_row(PAINTED, "Paint from Files", "[PAINT] Opened BMP")
            self.check_canvas_pixels(paint, "paint-reopened")
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()
        self.require(self.disk_tool("cat", disk, PAINTED) == saved,
                     "saved BMP is byte-identical after reboot and opening from Files")
        self.check_gemfs("after drawing, saving and rebooting")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--probe", default="build/canvasprobe.elf")
    parser.add_argument("--out", default="build/paint-smoke")
    parser.add_argument("--bpp", type=int, choices=(16, 24, 32), default=32)
    args = parser.parse_args()
    args.boot, args.cpu, args.memory = "disk", "pentium", 160
    args.vga_mem = 1 if args.bpp == 16 else 2
    args.no_acpi = args.no_data_disk = args.leftovers = args.selftest = False
    args.slow_writes, args.data_disk = 0, "gemfs"
    args.timeout, args.boot_timeout, args.app_timeout = 240, 45, 20
    args.expect_log = [f"Resolution: 800x600x{args.bpp}"]
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)

    test = PaintTest(args)
    try:
        test.run_test()
    except (smoke.SmokeError, OSError, AssertionError) as exc:
        print(f"ERROR  {exc}", file=sys.stderr)
        return 1
    if not all(ok for ok, _, _ in test.results):
        return 1
    print(f"PAINT: PASS ({len(test.results)} checks, {args.bpp} bpp)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
