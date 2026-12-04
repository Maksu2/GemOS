#!/usr/bin/env python3
"""FAT32/OHCI -> Files -> Photos/Paint -> PNG, at 800x600 in QEMU."""

import argparse
from base64 import b64decode
from pathlib import Path
import struct
import sys
import time
import zlib

import smoke
from test_paint import PaintTest
from test_usb_files import UsbTest, make_stick, options

JPEG = b64decode(
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAMCAgMCAgMDAwMEAwMEBQgFBQQEBQoHBwYIDAoMDAsK"
    "CwsNDhIQDQ4RDgsLEBYQERMUFRUVDA8XGBYUGBIUFRT/2wBDAQMEBAUEBQkFBQkUDQsNFBQUFBQU"
    "FBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBT/wAARCAAQACADAREA"
    "AhEBAxEB/8QAFQABAQAAAAAAAAAAAAAAAAAAAAf/xAAUEAEAAAAAAAAAAAAAAAAAAAAA/8QAFwEB"
    "AQEBAAAAAAAAAAAAAAAAAAgJBv/EABQRAQAAAAAAAAAAAAAAAAAAAAD/2gAMAwEAAhEDEQA/AJo4"
    "pcoCbr6ZjgKQgVpwAm6+mY4D/9k="
)
JPEG_PIXELS = [[(221, 45, 65)] * 16 + [(30, 70, 204)] * 16 for _ in range(16)]
PATH = "/Home/Zdjęcia z Łodzi/Album/"
EXPORTED = "/Home/export.png"
JPEG_EXPORTED = "/Home/from-jpeg.png"


def png_fixture():
    """RGBA on white. Exercise all filters and split the zlib stream."""
    width, height = 33, 21
    pixels = [[(30 + x * 5, 40 + y * 7, 10 + (x + y) * 4,
                (x * 13 + y * 17) % 256) for x in range(width)] for y in range(height)]
    expect = [[tuple((c * a + 255 * (255 - a) + 127) // 255 for c in (r, g, b))
               for r, g, b, a in row] for row in pixels]
    raw = bytearray()
    prior = bytes(width * 4)
    for y, row in enumerate(pixels):
        data = bytes(c for p in row for c in p)
        mode = y % 5
        raw.append(mode)
        for i, value in enumerate(data):
            a = data[i - 4] if i >= 4 else 0
            b = prior[i]
            c = prior[i - 4] if i >= 4 else 0
            p = a + b - c
            paeth = min((a, b, c), key=lambda n: abs(p - n))
            predict = (0, a, b, (a + b) // 2, paeth)[mode]
            raw.append((value - predict) & 255)
        prior = data

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data +
                struct.pack(">I", zlib.crc32(kind + data)))

    compressed = zlib.compress(raw)
    split = len(compressed) // 2
    image = (b"\x89PNG\r\n\x1a\n" +
             chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
             chunk(b"IDAT", compressed[:split]) + chunk(b"IDAT", compressed[split:]) +
             chunk(b"IEND", b""))
    return image, expect


def big_gray_jpeg():
    """12 MP with one 0 code for each DC difference and AC end-of-block."""
    def segment(marker, payload):
        return bytes((0xff, marker)) + struct.pack(">H", len(payload) + 2) + payload

    size = segment(0xc0, struct.pack(">BHHBBBB", 8, 3000, 4000, 1, 1, 0x11, 0))
    huffman = bytes((1,)) + bytes(15) + bytes((0,))
    return (b"\xff\xd8" + segment(0xdb, bytes(1) + b"\1" * 64) + size +
            segment(0xc4, bytes(1) + huffman + bytes((16,)) + huffman) +
            segment(0xda, bytes((1,1,0,0,63,0))) + bytes(46875) + b"\xff\xd9")


def exported_png(file):
    assert file[:8] == b"\x89PNG\r\n\x1a\n"
    data = bytearray()
    for size, kind, body in chunks(file):
        if kind == b"IHDR":
            width, height, depth, model, comp, filt, inter = struct.unpack(">IIBBBBB", body)
            assert (depth, model, comp, filt, inter) == (8, 2, 0, 0, 0)
        elif kind == b"IDAT":
            data.extend(body)
        elif kind == b"IEND":
            assert size == 0
    raw = zlib.decompress(data)
    pitch = 1 + width * 3
    assert len(raw) == height * pitch and not any(raw[::pitch])
    return [[tuple(raw[y * pitch + 1 + x * 3:y * pitch + 4 + x * 3])
             for x in range(width)] for y in range(height)]


def chunks(file):
    at = 8
    while at < len(file):
        size, kind = struct.unpack_from(">I4s", file, at)
        body = file[at + 8:at + 8 + size]
        assert zlib.crc32(kind + body) == struct.unpack_from(">I", file, at + 8 + size)[0]
        at += 12 + size
        yield size, kind, body
    assert at == len(file)


class PhotoTest(UsbTest, PaintTest):
    def boot_with_stick(self):
        self.prepare_disks()
        stick = Path(self.out) / "photos-stick.img"
        self.disks["stick"] = str(stick)
        self.png, self.reference = png_fixture()
        self.big = big_gray_jpeg()
        self.bad_jpeg = JPEG.replace(b"\xff\xc0", b"\xff\xc2", 1)
        self.bad_png = self.png[:-1] + bytes((self.png[-1] ^ 1,))
        make_stick(stick, [("Sample.png", "SAMPLE.PNG", self.png),
                           ("Łódź.jpg", "CAMERA.JPG", JPEG),
                           ("Huge.jpg", "HUGE.JPG", self.big),
                           ("Unsupported.jpeg", "BAD.JPG", self.bad_jpeg),
                           ("Bad CRC.png", "BAD.PNG", self.bad_png)])
        return smoke.sha256(stick)

    def folder_row(self, directory, name):
        disk = self.disks["data"]
        filesystem = smoke.load_mkgemfs().GemFS(disk)
        try:
            return [entry[4] for entry in filesystem.entries(filesystem.resolve(directory))].index(name)
        finally:
            filesystem.close()

    def gemfs_row(self, window, directory, name):
        self.open_row(window, self.folder_row(directory, name))

    def open_photo(self, files, name, ready="[PHOTOS] Opened image"):
        directory = PATH.rstrip("/")
        since = len(self.log_text())
        self.gemfs_row(files, directory, name)
        self.wait_line(ready, since)
        return self.wait_window(since, "Photos")

    def photo_pixels(self, viewer, pixels, shot, tolerance=0):
        self.pointer.move_to(viewer.title_bar())
        h, w = len(pixels), len(pixels[0])
        x, y, width, height = (0, 44, 620, 378) if smoke.REDESIGN_UI else (12, 41, 596, 376)
        left = viewer.x + 1 + x + (width - w) // 2
        top = viewer.y + smoke.CLIENT_TOP + y + (height - h) // 2

        def problem(image):
            for y, row in enumerate(pixels):
                for x, rgb in enumerate(row):
                    got = image.logical_rgb((left + x, top + y))
                    if got != rgb:
                        error = max(abs(a - b) for a, b in zip(got, rgb))
                        if (self.args.vga_mem == 1 and error > (8 if tolerance else 0)) or (
                                self.args.vga_mem != 1 and error > tolerance):
                            return f"({x},{y}): {got}, expected {rgb}"
            return None

        issue, _ = self.watch_screen(shot, problem, smoke.WINDOW_TIMEOUT)
        if not self.check(issue is None, "Photos pixels agree with independent fixture",
                          issue or shot + ".png"):
            raise smoke.SmokeError(issue)

    def import_from_usb(self, files):
        since = len(self.log_text())
        self.key("ctrl-u")
        self.wait_line("[EXPLORER] USB root opened", since)
        self.pointer.move_to(smoke.explorer_entry(files, 0))
        self.pointer.click()
        self.key("ctrl-c")
        self.key("ctrl-u")
        since = len(self.log_text())
        self.key("ctrl-v")
        self.wait_line("[EXPLORER] Pasted /Home/Zdjęcia z Łodzi", since)
        self.gemfs_row(files, "/Home", "Zdjęcia z Łodzi")
        self.wait_explorer_path("/Home/Zdjęcia z Łodzi")
        self.gemfs_row(files, "/Home/Zdjęcia z Łodzi", "Album")
        self.wait_explorer_path(PATH.rstrip("/"))

    def paint_export(self, source, target, save_as):
        paint = self.open_paint()
        self.click_client(paint, 73 if smoke.REDESIGN_UI else 100, 19)
        self.confirm_path(PATH + source, "[PAINT] Opened image")
        if save_as:
            # Confirming the imported PNG's path opens a replacement
            # prompt. Escape must preserve the original (including alpha).
            self.key("ctrl-s")
            self.key("ret")
            self.key("esc")
            if smoke.REDESIGN_UI:
                self.key("ctrl-shift-s")
            else:
                self.click_client(paint, 263, 19)
        else:
            self.key("ctrl-s")
        self.confirm_path(target, "[PAINT] Saved PNG")
        self.close(paint)

    def run_test(self):
        before = self.boot_with_stick()
        disk = self.disks["data"]
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), "Photos reached the desktop")
            files = self.open_explorer()
            self.import_from_usb(files)
            viewer = self.open_photo(files, "Sample.png")
            self.photo_pixels(viewer, self.reference, "png-import")
            since = len(self.log_text())
            self.key("r")
            self.wait_line("[PHOTOS] Rotated", since)
            rotated = [list(row) for row in zip(*self.reference[::-1])]
            self.photo_pixels(viewer, rotated, "png-rotated")
            self.key("equal")
            zoomed = [[p for rgb in row for p in (rgb, rgb)] for row in rotated for _ in range(2)]
            self.photo_pixels(viewer, zoomed, "png-zoomed")
            self.key("0")
            self.photo_pixels(viewer, rotated, "png-fit")
            since = len(self.log_text())
            self.key("pgdn")
            self.wait_line("[PHOTOS] Opened image", since)
            self.photo_pixels(viewer, JPEG_PIXELS, "jpeg-next", tolerance=2)
            since = len(self.log_text())
            self.key("pgup")
            self.wait_line("[PHOTOS] Opened image", since)
            self.photo_pixels(viewer, self.reference, "png-previous")
            self.close(viewer)

            start = time.monotonic()
            viewer = self.open_photo(files, "Huge.jpg")
            print(f"Photos: 12 MP JPEG reached the window in {time.monotonic() - start:.3f} s (QEMU)", flush=True)
            origin = (viewer.x + 311, viewer.y + smoke.CLIENT_TOP + (233 if smoke.REDESIGN_UI else 229))
            issue, _ = self.watch_screen("jpeg-reduced", lambda i:
                None if i.logical_rgb(origin) == (128,128,128) else "wrong reduced JPEG pixel",
                smoke.WINDOW_TIMEOUT)
            if issue:
                raise smoke.SmokeError(issue)
            self.require(True, "12 MP JPEG appears reduced and fits the window")
            self.close(viewer)

            viewer = self.open_photo(files, "Unsupported.jpeg", "[PHOTOS] Open refused")
            self.close(viewer)
            viewer = self.open_photo(files, "Bad CRC.png", "[PHOTOS] Open refused")
            self.close(viewer)

            self.paint_export("Sample.png", "export.png", True)
            self.paint_export("Łódź.jpg", "from-jpeg.png", False)
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()

        for name, content in (("Sample.png", self.png), ("Łódź.jpg", JPEG), ("Huge.jpg", self.big)):
            result = smoke.mkgemfs("cat", disk, PATH + name)
            self.require(result.returncode == 0 and result.stdout == content,
                         "USB and persisted GemFS bytes match for " + name)
        exported = self.disk_tool("cat", disk, EXPORTED)
        self.require(exported_png(exported) == self.reference, "Paint's PNG export matches every reference pixel")
        jpeg_export = exported_png(self.disk_tool("cat", disk, JPEG_EXPORTED))
        self.require(len(jpeg_export) == 16 and all(len(row) == 32 for row in jpeg_export) and
                     all(max(abs(a - b) for a, b in zip(p, r)) <= 2 for row, ref in
                         zip(jpeg_export, JPEG_PIXELS) for p, r in zip(row, ref)),
                     "Paint imports baseline JPEG and preserves its reference colors in PNG")
        self.require(smoke.sha256(self.disks["stick"]) == before, "photo USB image is unchanged")

        self.start_qemu("serial-reboot.log")
        try:
            self.require(self.boot() and self.desktop(), "Photos reboot reached the desktop")
            files = self.open_explorer()
            since = len(self.log_text())
            self.gemfs_row(files, "/Home", "export.png")
            self.wait_line("[PHOTOS] Opened image", since)
            viewer = self.wait_window(since, "Photos")
            self.photo_pixels(viewer, self.reference, "export-reopened")
            self.close(viewer)
            self.gemfs_row(files, "/Home", "Zdjęcia z Łodzi")
            self.wait_explorer_path("/Home/Zdjęcia z Łodzi")
            self.gemfs_row(files, "/Home/Zdjęcia z Łodzi", "Album")
            self.wait_explorer_path(PATH.rstrip("/"))
            viewer = self.open_photo(files, "Łódź.jpg")
            self.photo_pixels(viewer, JPEG_PIXELS, "Polish-photo-reopened", tolerance=2)
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()
        self.require(self.disk_tool("cat", disk, EXPORTED) == exported, "PNG is unchanged after reboot")
        self.check_gemfs("after photo import, export and reboot")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default="build/photos-smoke")
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--bpp", choices=(16,32), type=int, default=32)
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    config = options(args.out, args.image, args.bpp)
    config.timeout = 360
    test = PhotoTest(config)
    try:
        test.run_test()
    except (smoke.SmokeError, OSError, AssertionError, ValueError) as error:
        print(f"ERROR  {error}", file=sys.stderr)
        return 1
    if not all(ok for ok, _, _ in test.results):
        return 1
    print(f"PHOTOS: PASS ({len(test.results)} checks, {args.bpp} bpp)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
