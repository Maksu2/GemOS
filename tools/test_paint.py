#!/usr/bin/env python3
"""Two QEMU boots with Paint, a host BMP fixture and the Rust canvas probe."""

import argparse
from pathlib import Path
import re
import struct
import sys
import time

import smoke

WHITE = (255, 255, 255)
# userland/paint/main.c: its colours by their place in the row
COLORS = {0: (0x17, 0x17, 0x1c), 3: (0xb3, 0x20, 0x2e), 6: (0x3d, 0x9a, 0x50), 8: (0x2a, 0x55, 0xb8)}
WIDTH, HEIGHT = 600, 370  # a new picture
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
        self.click_at((window.x + 1 + x, window.y + 1 + y))
        time.sleep(0.1)

    def view_origin(self, window, width=WIDTH, height=HEIGHT):
        """Where the picture lies: in the middle of the ground at (54, 40)."""
        ground_w, ground_h = window.w - 2 - 66, window.h - 2 - 92
        return (window.x + 1 + 54 + (ground_w - width) // 2, window.y + 1 + 40 + (ground_h - height) // 2)

    def stroke(self, window, a, b=None):
        x, y = self.view_origin(window)
        self.pointer.move_to((x + a[0], y + a[1]))
        self.pointer.press()
        self.pointer.move_to((x + (b or a)[0], y + (b or a)[1]))
        self.pointer.release()

    def tool(self, window, index):
        self.click_client(window, 28, 58 + 40 * index)

    def color(self, window, index):
        self.click_client(window, 54 + 29 * index + 14, window.h - 2 - 27)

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
        self.launch_menu("paint")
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

    def save_as(self, name, ready, keys="ctrl-shift-s"):
        start = len(self.log_text())
        self.keys(keys)
        self.sheet("Save as", start)
        self.type_text(name + "\n")
        self.wait_line(ready, start)

    def draw_and_save(self):
        paint = self.open_paint()
        self.color(paint, 0)
        self.stroke(paint, (30, 30), (90, 30))      # brush
        self.tool(paint, 1)
        self.stroke(paint, (60, 30))                # eraser
        self.tool(paint, 2)
        self.color(paint, 3)
        self.stroke(paint, (120, 30), (160, 70))    # line
        self.tool(paint, 3)
        self.color(paint, 0)
        self.stroke(paint, (200, 30), (280, 90))    # rectangle
        self.tool(paint, 5)
        self.color(paint, 6)
        self.stroke(paint, (240, 60))               # bucket
        self.tool(paint, 4)
        self.color(paint, 8)
        self.stroke(paint, (320, 30), (400, 90))    # ellipse
        self.tool(paint, 0)
        self.stroke(paint, (500, 200))
        start = len(self.log_text())
        self.keys("ctrl-z")
        self.wait_line("[PAINT] Undo", start)
        self.check_canvas_pixels(paint, "paint-drawn")
        self.save_as("paint-test.bmp", "[PAINT] Saved BMP", "ctrl-s")
        self.close(paint)

    @staticmethod
    def sample_pixels():
        black, red, green, blue = (COLORS[i] for i in (0, 3, 6, 8))
        return {(32, 30): black, (88, 30): black, (60, 30): WHITE, (45, 40): WHITE, (140, 50): red,
                (200, 60): black, (240, 60): green, (190, 60): WHITE, (360, 30): blue,
                (320, 60): blue, (360, 60): WHITE, (500, 200): WHITE}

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
        image = self.screendump(shot)
        self.shown = [[image.logical_rgb((x0 + x, y0 + y)) for x in range(WIDTH)] for y in range(HEIGHT)]

    def round_trip_host_fixture(self):
        paint = self.open_paint()
        start = len(self.log_text())
        self.keys("ctrl-o")
        self.sheet("Open", start)
        self.keys("f", "ret")  # the next name with this letter
        self.wait_line("[PAINT] Opened BMP", start)
        self.save_as("host-copy.bmp", "[PAINT] Saved BMP")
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
        self.require((len(rows[0]), len(rows)) == (WIDTH, HEIGHT), "saved BMP has document dimensions")
        self.require(all(rows[y][x] == rgb for (x, y), rgb in self.sample_pixels().items()),
                     "saved BMP matches all brush, eraser, shape, bucket and undo sample pixels")
        self.require(all(a == b for shown, row in zip(self.shown, rows) for a, b in zip(shown, row)),
                     "the whole BMP is the picture that was on the screen")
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
