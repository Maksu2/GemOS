#!/usr/bin/env python3
"""Open Files in QEMU, browse FAT32/OHCI and import into GemFS."""

import argparse
from pathlib import Path
import runpy
import re
import struct
import sys
import time

import smoke
from test_paint import fixture as bmp_fixture


def make_stick(path, fixtures, malformed_names=False):
    """A normal MBR FAT32 disk with LFNs spanning two directory clusters."""
    fat = runpy.run_path(smoke.MKSTICK)
    fat["make"](str(path), [], 40, "PHOTOS", False)
    photo = bmp_fixture()[0]
    big = smoke.random_bytes(49371, 0x0600)
    with path.open("r+b") as f:
        start = fat["START"]
        f.seek(start * 512)
        bpb = f.read(512)
        fat_sectors = struct.unpack_from("<I", bpb, 36)[0]
        fat_start = start + struct.unpack_from("<H", bpb, 14)[0]
        data_start = fat_start + 2 * fat_sectors
        cluster = 10

        def write_chain(content, broken=False):
            nonlocal cluster
            first = cluster
            count = max(1, (len(content) + 511) // 512)
            cluster += count
            f.seek((data_start + first - 2) * 512)
            f.write(content.ljust(count * 512, b"\0"))
            for copy in range(2):
                for index in range(count):
                    value = first + index + 1 if index + 1 < count else 0x0fffffff
                    if broken and index == 1:
                        value = first  # loop before the file's declared end
                    f.seek((fat_start + copy * fat_sectors) * 512 + 4 * (first + index))
                    f.write(struct.pack("<I", value))
            return first

        def records(name, alias, first, size, attr):
            short = fat["short_name"](alias)
            entry = bytearray(32)
            entry[:11] = short
            entry[11] = attr
            struct.pack_into("<H", entry, 20, first >> 16)
            struct.pack_into("<HI", entry, 26, first & 0xffff, size)
            return b"".join(fat["long_entries"](name, short)) + entry

        files = [("Świt nad rzeką.bmp", "SWIT.BMP", photo),
                 ("Rozległe zdjęcie z aparatu.jpg", "ROZL.JPG", big)] + fixtures
        # The first LFN begins at slot 15, so part of that chain is in a
        # different sector. Deleted entries are not shown in Files.
        leaf = bytes([0xe5]) + bytes(31)
        album_content = leaf * 15 + b"".join(
            records(name, alias, write_chain(content), len(content), 0x20)
            for name, alias, content in files)
        album_content += records("._Świt nad rzeką.bmp", "JUNK.BMP", write_chain(b"junk"), 4, 0x20)
        if malformed_names:
            broken = bytearray(records("Błędny.txt", "ZAPAS.TXT", write_chain(b"surrogate"), 9, 0x20))
            struct.pack_into("<H", broken, 1, 0xd800)  # an unmatched high surrogate
            album_content += broken
            broken = bytearray(records("Suma błędu.txt", "SUMA.TXT", write_chain(b"checksum"), 8, 0x20))
            broken[13] ^= 1
            album_content += broken
            album_content += records("a" + "ą" * 40 + ".jpg", "DLUGI.JPG",
                                     write_chain(b"shortened"), 9, 0x20)
        album = write_chain(album_content + bytes(32))
        parent = write_chain(records("Album", "ALBUM", album, 0, 0x10) + bytes(32))
        damaged = write_chain(big[:1024], broken=True)
        bad_folder = write_chain(
            records("Good.txt", "GOOD.TXT", write_chain(b"good"), 4, 0x20) +
            records("Bad.jpg", "BAD.JPG", damaged, len(big), 0x20) + bytes(32))

        # Root's first sector can hold both entries. Leave the volume
        # label created by mkstick intact.
        f.seek(data_start * 512 + 32)
        f.write(records("Zdjęcia z Łodzi", "PHOTOS", parent, 0, 0x10) +
                records("Broken album", "BROKEN", bad_folder, 0, 0x10) + bytes(32))
    return photo, big


class UsbTest(smoke.Smoke):
    def require(self, condition, description):
        if not self.check(condition, description):
            raise smoke.SmokeError(description)

    def wait_line(self, needle, since):
        self.require(bool(self.wait_for(lambda t: needle in t[since:], self.args.app_timeout)), needle)

    def key(self, key):
        self.monitor.cmd("sendkey " + key)
        time.sleep(0.22)

    def open_row(self, window, row):
        self.pointer.move_to(smoke.explorer_entry(window, row))
        self.pointer.double_click()

    def run_test(self):
        self.prepare_disks()
        disk = self.disks["data"]
        stick = Path(self.out) / "photos-stick.img"
        self.disks["stick"] = str(stick)
        photo, big = make_stick(stick, [], malformed_names=True)
        before = smoke.sha256(stick)
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), "USB test reached the desktop")
            window = self.open_explorer()
            point = ((window.x + 45, window.y + smoke.CLIENT_TOP + 179) if smoke.REDESIGN_UI
                     else (window.x + window.w - 42, window.y + 42))
            self.pointer.move_to(point)
            since = len(self.log_text())
            self.pointer.click()  # USB source button
            self.wait_line("[EXPLORER] USB root opened", since)
            controller = getattr(self.args, "usb_controller", None)
            if controller:
                self.wait_line(f"[USB] Storage using {controller.upper()}, hub depth "
                               f"{self.args.usb_hubs}", since)
            since = len(self.log_text())
            self.open_row(window, 0)
            self.wait_line("[EXPLORER] USB folder opened", since)
            since = len(self.log_text())
            self.open_row(window, 0)
            self.wait_line("[EXPLORER] USB folder opened", since)
            self.screendump("usb-subfolder")
            self.pointer.move_to(smoke.explorer_entry(window, 0))
            self.pointer.click()
            self.key("ctrl-c")
            self.key("ctrl-u")
            since = len(self.log_text())
            self.key("ctrl-v")
            self.wait_line("[EXPLORER] Pasted /Home/Świt nad rzeką.bmp", since)

            since = len(self.log_text())
            self.key("ctrl-u")
            self.wait_line("[EXPLORER] USB root opened", since)
            self.pointer.move_to(smoke.explorer_entry(window, 0))
            self.pointer.click()
            self.key("ctrl-c")
            self.key("ctrl-u")
            since = len(self.log_text())
            self.key("ctrl-v")
            self.wait_line("[EXPLORER] Pasted /Home/Zdjęcia z Łodzi", since)

            since = len(self.log_text())
            self.key("ctrl-u")
            self.wait_line("[EXPLORER] USB root opened", since)
            self.pointer.move_to(smoke.explorer_entry(window, 1))
            self.pointer.click()
            self.key("ctrl-c")
            self.key("ctrl-u")
            since = len(self.log_text())
            self.key("ctrl-v")
            self.wait_line("[EXPLORER] USB copy failed", since)

            if getattr(self.args, "disconnect", False):
                since = len(self.log_text())
                self.key("ctrl-u")
                self.wait_line("[EXPLORER] USB root opened", since)
                self.pointer.move_to(smoke.explorer_entry(window, 0))
                self.pointer.click()
                self.key("ctrl-c")
                self.key("ctrl-u")
                before_detach = smoke.mkgemfs("ls", disk, "/Home")
                self.require(before_detach.returncode == 0 and b'id "stickdev"' in
                             self.monitor.cmd("info qtree"), "storage is present before detach")
                self.monitor.cmd("device_del stickdev")
                self.require(self.wait_for(lambda _: b'id "stickdev"' not in
                                           self.monitor.cmd("info qtree"), 5),
                             "QEMU detached the storage device")
                since = len(self.log_text())
                self.key("ctrl-v")
                self.wait_line("[EXPLORER] USB copy failed", since)
                after_detach = smoke.mkgemfs("ls", disk, "/Home")
                self.require(after_detach.returncode == 0 and after_detach.stdout == before_detach.stdout,
                             "a disconnected source leaves GemFS Home unchanged")

            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()

        def identical(path, expected):
            result = smoke.mkgemfs("cat", disk, path)
            self.require(result.returncode == 0 and result.stdout == expected,
                         f"GemFS has the original bytes in {path}")

        identical("/Home/Świt nad rzeką.bmp", photo)
        album = "/Home/Zdjęcia z Łodzi/Album/"
        identical(album + "Świt nad rzeką.bmp", photo)
        identical(album + "Rozległe zdjęcie z aparatu.jpg", big)
        self.require(smoke.mkgemfs("ls", disk, "/Home/Broken album").returncode != 0,
                     "broken FAT chain rolls back files and the new folder")
        folder = smoke.mkgemfs("ls", disk, album)
        self.require(folder.returncode == 0 and len(folder.stdout.splitlines()) == 5,
                     "AppleDouble companion and deleted entries are skipped")
        identical(album + "ZAPAS.TXT", b"surrogate")
        identical(album + "SUMA.TXT", b"checksum")
        shortened = re.search(r" (aą{20}~[0-9a-f]{8}\.jpg)$", folder.stdout.decode("utf-8"), re.M)
        self.require(shortened, "long UTF-8 name shortens at a code point boundary")
        identical(album + shortened.group(1), b"shortened")
        self.require(smoke.sha256(stick) == before, "USB image unchanged byte for byte")
        self.check_gemfs("after USB imports")


def options(out, image, bpp):
    return argparse.Namespace(
        out=out, image=image, cpu="pentium", memory=160, vga_mem=1 if bpp == 16 else 2,
        boot="disk", no_acpi=False, no_data_disk=False, leftovers=False, selftest=False,
        slow_writes=0, data_disk="gemfs", timeout=180, boot_timeout=45, app_timeout=25,
        expect_log=[f"Resolution: 800x600x{bpp}"],
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default="build/usb-files-smoke")
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--bpp", type=int, choices=(16, 32), default=32)
    parser.add_argument("--usb-controller", choices=("ohci", "uhci"))
    parser.add_argument("--usb-hubs", type=int, choices=(0, 1, 2), default=0)
    parser.add_argument("--disconnect", action="store_true")
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    config = options(args.out, args.image, args.bpp)
    config.usb_controller = args.usb_controller or "ohci"
    config.usb_hubs = args.usb_hubs
    config.disconnect = args.disconnect
    test = UsbTest(config)
    try:
        test.run_test()
    except (smoke.SmokeError, OSError) as exc:
        print(f"ERROR  {exc}", file=sys.stderr)
        return 1
    if not all(passed for passed, _, _ in test.results):
        return 1
    print(f"USB FILES: PASS ({len(test.results)} checks, {args.bpp} bpp)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
