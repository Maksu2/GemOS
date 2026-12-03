#!/usr/bin/env python3
"""Upgrade an older disk with Rich Text and open its saved RTF from Files."""

import argparse
from pathlib import Path

import smoke
from test_richtext import RichTextTest, TITLE
from test_usb_files import options


class HardwareUpgrade(RichTextTest):
    def file_bytes(self, disk, path):
        result = smoke.mkgemfs("cat", disk, path)
        self.require(result.returncode == 0, f"{path} exists")
        return result.stdout

    def run_test(self):
        base = self.args.upgrade_from
        paths = ["/Home/" + TITLE, "/Home/Łódź.txt"]
        paths.extend("/Apps/rich-text/" + name for name in ("RICHTEXT.ELF", "PACKAGE.INF"))
        assets = Path(__file__).resolve().parents[1] / "assets/richtext"
        paths.extend("/Apps/rich-text/" + path.name for path in sorted(assets.iterdir()))
        original = {path: self.file_bytes(base, path) for path in paths}
        self.prepare_disks()
        disk = self.disks["data"]
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), "old desktop boots")
            self.wait_line("[BOOT] GemOS " + self.args.from_version + "\r", 0)
            self.upgrade()
            self.shutdown()
        finally:
            self.stop_qemu()

        try:
            self.secondary_boot("serial-upgraded.log")
            self.check_upgraded()
            files = self.open_explorer()
            since = len(self.log_text())
            self.home_file(files, TITLE)
            pid, window = self.rich_window(since)
            self.wait_line("[RICHTEXT] Opened RTF", since)
            page = self.capture_page(window, "Rich-Text-after-update")
            self.fit_all_faces(page)
            self.key("ctrl-end")
            self.verify_last_face(self.capture_page(window, "Rich-Text-after-update-end"))
            self.close_window(window)
            self.wait_line(f"[PROC] Reaped PID={pid} exit=0", since)
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()

        self.verify_document(disk)
        for path, data in original.items():
            self.require(self.file_bytes(disk, path) == data, f"{path} survived byte for byte")
        self.check_upgrade_files()
        self.check_gemfs("after system upgrade")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", required=True)
    parser.add_argument("--upgrade-from", required=True)
    parser.add_argument("--from-version", default="0.9.0")
    parser.add_argument("--bpp", type=int, choices=(16, 32), default=32)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    config = options(args.out, args.image, args.bpp)
    config.upgrade_from = args.upgrade_from
    config.from_version = args.from_version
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
