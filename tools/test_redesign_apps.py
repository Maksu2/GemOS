#!/usr/bin/env python3
"""Exercise the redesigned GemOS apps and collect real VGA screenshots."""

import argparse
from pathlib import Path
import re
import subprocess
import time

import smoke
from test_richtext import RichTextTest, read_runs
from test_usb_files import options


class AppTest(RichTextTest):
    def shell_app(self, label):
        since = len(self.log_text())
        self.launch_menu(label, None, None)
        return since

    def task_manager(self):
        since = self.shell_app("task manager")
        placed = self.wait_for(lambda log: re.search(r"\[WM\] Placed " + smoke.Window.GEOMETRY,
                                                     log[since:]), self.args.app_timeout)
        self.require(placed, "Task Manager opens from Start")
        window = smoke.Window.parse(placed)
        self.click_client(window, 156, 17)
        self.click_client(window, 56, 144)
        self.pointer.move_to(window.title_bar())
        time.sleep(2.2)
        self.screendump("ram-idle")
        self.click_client(window, 56, 210)
        self.pointer.move_to(window.title_bar())
        self.screendump("task-manager-disk")
        self.click_client(window, 56, 78)
        self.pointer.move_to(window.maximize_button())
        maximize = self.logged_frame("Maximized", self.pointer.click)
        self.require(maximize is not None and str(maximize) == str(self.work_area()),
                     "Task Manager maximizes above the taskbar")
        self.pointer.move_to((790, 18))
        self.screendump("task-manager")
        self.close_window(maximize)

    def format_document(self):
        self.open_versions("Rich Text")
        self.require(self.versions_key("ret", r"\[PKG\] Installed rich-text " +
                                       re.escape(smoke.this_version()),
                                       "Version Manager installs the redesigned Rich Text"),
                     "Rich Text is installed from USB")
        self.close_window(self.versions_window)
        self.pointer.move_to(smoke.START_BUTTON)
        self.pointer.click()
        self.pointer.move_to((600, 450))
        self.screendump("start-installed-apps")
        self.key("esc")
        since = self.shell_app("rich text")
        pid, window = self.rich_window(since)
        self.click_client(window, 265, 17)
        self.click_client(window, 265, 43 + 2 * 27 + 12)
        self.click_client(window, 430, 17)
        self.click_client(window, 422, 43 + 5 * 27 + 12)
        self.click_client(window, 496, 19)
        self.click_client(window, 529, 19)
        self.type_text("Zażółć")
        self.screendump("rich-text")
        self.key("ctrl-s")
        self.type_text("Redesign.rtf")
        since = len(self.log_text())
        self.key("ret")
        self.wait_line("[RICHTEXT] Saved RTF", since)
        self.close_window(window)
        self.wait_line(f"[PROC] Reaped PID={pid} exit=0", since)
        saved = smoke.mkgemfs("cat", self.disks["data"], "/Home/Redesign.rtf")
        self.require(saved.returncode == 0 and
                     read_runs(saved.stdout) == [(c, 2, 20, 3) for c in "Zażółć"],
                     "RTF records Polish text, selected font, 20 pt, bold and italic")

    def editor_menu(self):
        pid, editor = self.open_hosted_app(*smoke.APPS[2][:3])
        self.pointer.move_to((editor.x + editor.w - 140, editor.y + 17))
        self.pointer.click()
        self.screendump("text-editor-menu")
        since = len(self.log_text())
        self.pointer.move_to((editor.x + editor.w - 135, editor.y + 34 + 5 * 28 + 13))
        self.pointer.click()
        self.wait_line(f"[PROC] Reaped PID={pid} exit=0", since)

    def run_apps(self, richtext):
        self.prepare_disks()
        stick = Path(self.out, "richtext-stick.img")
        subprocess.run([smoke.MKSTICK, str(stick), richtext], check=True)
        self.disks["stick"] = str(stick)
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), "GemOS desktop is usable")
            self.wait_line("[BOOTLOG] Saved /Boot log.txt", 0)
            self.task_manager()
            self.editor_menu()
            self.format_document()
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()

        self.start_qemu("serial-reboot.log")
        try:
            self.require(self.boot() and self.desktop(), "desktop after restart")
            files = self.open_explorer()
            before = len(self.log_text())
            self.home_file(files, "Redesign.rtf")
            pid, window = self.rich_window(before)
            self.wait_line("[RICHTEXT] Opened RTF", before)
            self.screendump("rich-text-reopened")
            self.close_window(window)
            self.wait_line(f"[PROC] Reaped PID={pid} exit=0", before)
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True)
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--richtext", default="build/RICHTEXT.GPK")
    parser.add_argument("--bpp", type=int, choices=(16, 32), default=32)
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    test = AppTest(options(args.out, args.image, args.bpp))
    try:
        test.run_apps(args.richtext)
    except (OSError, smoke.SmokeError) as err:
        print(f"REDESIGN APPS: FAIL ({err})", flush=True)
        return 1
    if not all(passed for passed, _, _ in test.results):
        return 1
    print(f"REDESIGN APPS: PASS ({len(test.results)} checks, {args.bpp} bpp)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
