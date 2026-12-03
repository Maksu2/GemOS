#!/usr/bin/env python3
"""Exercise GemOS desktop tools in a disk-booted Pentium-class VM."""

import argparse
import re
import time
from pathlib import Path

import smoke
from test_usb_files import options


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

    def system_window(self, title, item):
        since = len(self.log_text())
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
        self.pointer.move_to((window.x + 1 + x, window.y + 27 + y))
        self.pointer.click()

    def test_clock(self):
        clock = self.system_window('Date & Time', 2)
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

    def run(self):
        self.prepare_disks()
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), 'desktop is usable')
            self.require(all(msg in self.log_text() for msg in self.args.expect_log),
                         f'video profile: {self.args.expect_log[0]}')
            self.test_clock()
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
    args = parser.parse_args()
    config = options(str(args.out), args.image, args.bpp)
    config.no_acpi = args.no_acpi
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    LaptopTest(config).run()


if __name__ == '__main__':
    main()
