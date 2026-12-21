#!/usr/bin/env python3
"""Exercise GemOS desktop tools in a disk-booted Pentium-class VM."""

import argparse
import re
import time
from pathlib import Path

import smoke
from test_usb_files import options


SETTINGS = ("Date & Time", "Wallpaper")  # kernel/gui/topbar/topbar.c, shell_init
MENU_ROW = 28                            # MENU_ITEM_HEIGHT


class LaptopTest(smoke.Smoke):
    def require(self, value, label):
        if not self.check(bool(value), label):
            raise smoke.SmokeError(label)
        return value

    def wait_line(self, text, since=0):
        return self.require(self.wait_for(lambda log: text in log[since:], 20), text)

    def choose(self, menu, item):
        self.pointer.home()
        self.pointer.move_to(menu)
        self.pointer.click()
        time.sleep(0.25)
        self.pointer.move_to(smoke.menu_item(menu[0] + 20, item))
        self.pointer.click()

    def choose_setting(self, item):
        """Start -> Settings opens a menu right above the taskbar."""
        self.launch_menu("settings", None, None)
        time.sleep(0.25)
        bottom = smoke.SCREEN_SIZE[1] // smoke.UI_SCALE - smoke.DOCK_HEIGHT - 8
        self.pointer.move_to((100, bottom - 1 - MENU_ROW * (len(SETTINGS) - item) + MENU_ROW // 2))
        self.pointer.click()

    def system_window(self, title, item):
        since = len(self.log_text())
        if smoke.REDESIGN_UI and title in SETTINGS:
            self.choose_setting(SETTINGS.index(title))
        elif smoke.REDESIGN_UI:
            self.launch_menu("hardware" if title == "Hardware Info" else "task manager", None, None)
        else:
            self.choose(smoke.MENU_GEMOS, item)
        self.wait_line('[APP] Opening: ' + title, since)
        pattern = r'\[WM\] Placed ' + smoke.Window.GEOMETRY
        placed = self.require(self.wait_for(lambda log: re.search(pattern, log[since:]), 10),
                              title + ' opens a window')
        window = smoke.Window.parse(placed)
        self.require(self.check_window_drawn(title, window, title.lower().replace(' ', '-')),
                     title + ' is drawn')
        return window

    def click_client(self, window, x, y):
        self.pointer.move_to((window.x + 1 + x, window.y + smoke.CLIENT_TOP + y))
        self.pointer.click()

    def test_clock(self):
        clock = self.system_window('Date & Time', 2)
        if self.args.rtc_base:
            self.wait_line('[RTC] Date unavailable or reset')
        since = len(self.log_text())
        self.type_text('20310229184705')
        self.monitor.cmd('sendkey ret')
        self.wait_line('[RTC] Rejected invalid date/time', since)
        self.click_client(clock, 26, 76)
        since = len(self.log_text())
        self.type_text('20320229184705')
        self.click_client(clock, 35, 126)
        self.wait_line('[RTC] Date/time written and read back', since)
        self.pointer.move_to(clock.title_bar())
        time.sleep(0.3)
        self.screendump('clock-set')
        self.close_window(clock)

    def close_window(self, window):
        self.pointer.move_to(window.close_button())
        self.pointer.click()

    def start_terminal(self):
        since = len(self.log_text())
        if smoke.REDESIGN_UI:
            self.launch_menu("terminal", None, None)
        else:
            self.choose(smoke.MENU_APPS, 1)
        pattern = r"\[CONSOLE\] Opened PID=(\d+)"
        opened = self.require(self.wait_for(lambda log: re.search(pattern, log[since:]), 10),
                              'Terminal starts from Apps')
        return int(opened.group(1))

    def test_tasks(self):
        original = self.start_terminal()
        tasks = self.system_window('Task Manager', 3)
        self.click_client(tasks, 58, 107)  # kernel PID 0
        since = len(self.log_text())
        self.click_client(tasks, 58, 385)
        self.wait_line('[TASKS] Protected process', since)
        self.click_client(tasks, 58, 128)  # Terminal
        since = len(self.log_text())
        self.click_client(tasks, 58, 385)
        self.wait_line(f'[TASKS] Confirmation requested for PID={original}', since)
        self.pointer.move_to((115, 578) if smoke.REDESIGN_UI else (41, 584))
        self.pointer.click()
        self.monitor.cmd('sendkey esc')
        self.wait_line(f'[PROC] Reaped PID={original} exit=0', since)
        replacement = self.start_terminal()
        self.require(replacement > original, 'replacement has a fresh PID')
        self.pointer.move_to(tasks.title_bar())
        self.pointer.click()
        since = len(self.log_text())
        self.click_client(tasks, 58, 385)
        self.wait_line('[TASKS] Confirmed process is gone', since)
        self.require(f'[PROC] Reaped PID={replacement}' not in self.log_text(),
                     'stale confirmation keeps the replacement alive')
        self.click_client(tasks, 58, 128)
        since = len(self.log_text())
        self.click_client(tasks, 58, 385)
        self.wait_line(f'[TASKS] Confirmation requested for PID={replacement}', since)
        self.screendump('task-confirmation')
        self.click_client(tasks, 58, 385)
        self.wait_line(f'[PROC] Reaped PID={replacement} exit=143', since)
        self.close_window(tasks)

    def test_hardware(self):
        hardware = self.system_window('Hardware Info', 4)
        functions = re.search(r'\[HARDWARE\] PCI functions found: (\d+)', self.log_text())
        self.require(functions and int(functions.group(1)) >= 5, 'PCI devices were enumerated')
        self.click_client(hardware, 158, 28)
        self.pointer.move_to(hardware.title_bar())
        time.sleep(0.3)
        self.screendump('hardware-pci')
        self.close_window(hardware)

    def run(self):
        self.prepare_disks()
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), 'desktop is usable')
            self.require(all(msg in self.log_text() for msg in self.args.expect_log),
                         f'video profile: {self.args.expect_log[0]}')
            self.test_clock()
            self.test_tasks()
            self.test_hardware()
            self.shutdown()
            if self.args.no_acpi:
                self.require('[POWER] Trying BIOS APM' in self.log_text(), 'APM was attempted')
            else:
                self.require('[POWER] ACPI S5 requested' in self.log_text(), 'ACPI S5 was used')
            self.require(all(ok for ok, _, _ in self.results), 'laptop checks')
        finally:
            self.stop_qemu()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--image', default='build/gemos.img')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--bpp', type=int, choices=(16, 32), default=32)
    parser.add_argument('--no-acpi', action='store_true')
    parser.add_argument('--rtc-reset', action='store_true')
    args = parser.parse_args()
    config = options(str(args.out), args.image, args.bpp)
    config.no_acpi = args.no_acpi
    config.rtc_base = "1999-01-01T00:00:00" if args.rtc_reset else None
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    LaptopTest(config).run()


if __name__ == '__main__':
    main()
