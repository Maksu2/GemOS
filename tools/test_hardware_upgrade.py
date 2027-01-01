#!/usr/bin/env python3
"""Update a disk with an older GemOS and Rich Text; both keep their files."""

import argparse
import re
import struct
from pathlib import Path

import smoke
from test_richtext import RichTextTest, TITLE, document, write_runs
from test_usb_files import options

APP = "/Apps/rich-text"
PLAIN = "/Home/Łódź.txt"


def package_files(path):
    """What Version Manager puts in /Apps for a package (docs/PACKAGES.md):
    its files, and its header as PACKAGE.INF."""
    data = Path(path).read_bytes()
    files = {"PACKAGE.INF": data[:128]}
    for i in range(data[17]):
        name, offset, size = struct.unpack_from("<48sII", data, 128 + 64 * i)
        files[name.rstrip(b"\0").decode()] = data[offset:offset + size]
    return files


class HardwareUpgrade(RichTextTest):
    def file_bytes(self, disk, path):
        result = smoke.mkgemfs("cat", disk, path)
        self.require(result.returncode == 0, f"{path} exists")
        return result.stdout

    def old_disk(self, disk):
        """The disk as its user left it: Rich Text of that version installed,
        a document in it and a text file."""
        for path in ("/Home", "/Apps", APP):
            smoke.mkgemfs("mkdir", disk, path)
        contents = {f"{APP}/{name}": data for name, data in
                    package_files(self.args.old_richtext).items()}
        contents["/Home/" + TITLE] = write_runs(document())
        contents[PLAIN] = "Istniejący plik, żółć\n".encode()
        for path, data in contents.items():
            host = Path(self.out, "file.bin")
            host.write_bytes(data)
            system = ("--system",) if path.startswith(APP) else ()
            result = smoke.mkgemfs("put", *system, disk, str(host), path)
            self.require(result.returncode == 0, "prepared " + path)
        return contents

    def run_test(self):
        self.prepare_disks()
        disk = self.disks["data"]
        original = self.old_disk(disk)
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), "old desktop boots")
            self.wait_line(f"[BOOT] GemOS {smoke.disk_version(self.args.upgrade_from)}\r", 0)
            self.wait_line("[PKG] Installed apps: 1", 0)
            self.upgrade()
            self.shutdown()
        finally:
            self.stop_qemu()

        # the first start still comes from the old loader, the second from
        # the one the new kernel has brought
        for start, line in (("first", "[BOOT] New loader in sector "),
                            ("second", "[BOOT] Loader revision ")):
            try:
                self.secondary_boot(f"serial-{start}-start.log")
                self.require(self.wait_for(lambda log: line in log, 20), f"{start} start: {line}...")
                self.wait_line("[PKG] Installed apps: 1", 0)
                if start == "first":
                    self.check_upgraded()
                self.open_document(start)
                self.scan_log()
                self.shutdown()
            finally:
                self.stop_qemu()

        self.verify_document(disk)
        for path, data in original.items():
            self.require(self.file_bytes(disk, path) == data, f"{path} survived byte for byte")
        self.check_upgrade_files()
        self.check_gemfs("after system upgrade")

    def open_document(self, start):
        files = self.open_explorer()
        since = len(self.log_text())
        self.home_file(files, TITLE)
        pid, window = self.rich_window(since)
        self.wait_line("[RICHTEXT] Opened RTF", since)
        page = self.capture_page(window, f"Rich-Text-{start}-start")
        # the older Rich Text keeps its own layout
        self.require(len({page[i:i + 3] for i in range(0, len(page), 3)}) > 4, "the document is drawn")
        self.close_window(window)
        self.wait_line(f"[PROC] Reaped PID={pid} exit=0", since)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--upgrade-from", required=True, metavar="IMAGE",
                        help="a system disk of an older GemOS")
    parser.add_argument("--old-richtext", metavar="GPK",
                        help="its Rich Text (default: RICHTEXT.GPK next to it)")
    parser.add_argument("--bpp", type=int, choices=(16, 32), default=32)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    config = options(args.out, args.image, args.bpp)
    config.upgrade_from = args.upgrade_from
    config.old_richtext = args.old_richtext or Path(args.upgrade_from).with_name("RICHTEXT.GPK")
    config.timeout = 300
    test = HardwareUpgrade(config)
    try:
        test.run_test()
    except (smoke.SmokeError, OSError) as exc:
        print(f"ERROR  {exc}")
        return 1
    if not all(passed for passed, _, _ in test.results):
        return 1
    print(f"HARDWARE UPGRADE: PASS ({len(test.results)} checks, {args.bpp} bpp)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
