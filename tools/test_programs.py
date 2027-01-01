#!/usr/bin/env python3
"""Settings and Tasks: the colour, the brightness and the language of the
system survive a restart, the clock can be set, a program can be ended."""

import argparse
import re
import time

import smoke
from test_usb_files import options


class ProgramsTest(smoke.Smoke):
    def require(self, value, label):
        if not self.check(bool(value), label):
            raise smoke.SmokeError(label)
        return value

    def wait_line(self, text, since=0):
        return self.require(self.wait_for(lambda log: text in log[since:], 20), text)

    def system_window(self, name):
        """A program of the kernel: only the window manager logs it."""
        since = len(self.log_text())
        self.launch_menu(smoke.PROGRAMS[name])
        placed = self.require(self.wait_for(lambda log: re.search(
            r'\[WM\] Placed ' + smoke.Window.GEOMETRY, log[since:]), 10), name + ' opens a window')
        window = smoke.Window.parse(placed)
        self.require(self.check_window_drawn(name, window), name + ' is drawn')
        return window

    def click_client(self, window, x, y):
        self.click_at((window.x + 1 + x, window.y + 1 + y))
        time.sleep(0.25)

    def close_window(self, window):
        self.click_at(window.close_button())
        time.sleep(0.3)

    # Settings (apps/system/settings.c): the sections on the left, and what
    # the chosen one holds from (186, 66)
    def section(self, window, index):
        self.click_client(window, 80, 26 + 31 * index)

    def blue_and_dark(self, image):
        width, height = (v // smoke.UI_SCALE for v in smoke.SCREEN_SIZE)
        red, green, blue = image.logical_rgb((width - 25, height // 2))
        if not (blue > green + 10 and blue > red + 10 and blue < 0x80):
            return 'the desktop is #%02x%02x%02x' % (red, green, blue)
        dock = image.logical_rgb((width // 2, height - 11))
        return None if max(dock) < 0x50 else 'the dock is #%02x%02x%02x' % dock

    def test_settings(self):
        settings = self.system_window('Settings')
        since = len(self.log_text())
        self.click_client(settings, 186 + 46 + 17, 92 + 17)   # Sapphire
        self.click_client(settings, 186 + 150, 174 + 14)      # Dark
        issue, _ = self.watch_screen('sapphire-dark', self.blue_and_dark, 6)
        self.require(issue is None, 'the whole desktop is sapphire and dark' + (f' ({issue})' if issue else ''))
        self.wait_line('[SETTINGS] Saved', since)

        self.section(settings, 1)                             # Date and time
        self.click_client(settings, 186 + 96 + 88 - 46 + 11, 66 + 72 + 26 + 48 + 26 + 15)  # a minute more
        since = len(self.log_text())
        self.click_client(settings, settings.w - 28 - 30, settings.h - 46 + 14)            # Set
        self.wait_line('[RTC] Date/time written and read back', since)
        self.section(settings, 3)                             # This computer
        found = re.search(r'\[HARDWARE\] PCI functions found: (\d+)', self.log_text())
        self.require(found and int(found[1]) >= 5, 'the hardware is listed')
        self.screendump('this-computer')

        self.section(settings, 2)                             # Language
        since = len(self.log_text())
        self.click_client(settings, 186 + 20, 66 + 34 + 13)   # English
        self.wait_line('[SETTINGS] Saved', since)
        self.park()
        self.same_as_full('english', 'in another colour and language')
        self.close_window(settings)

    def test_tasks(self):
        pid, _ = self.open_program('Terminal')
        tasks = self.system_window('Tasks')
        self.click_client(tasks, 120, 48 + 24 + 32 + 16)      # the first program
        since = len(self.log_text())
        self.click_client(tasks, tasks.w - 50, tasks.h - 30)  # End
        self.wait_line(f'[TASKS] Confirmation requested for PID={pid}', since)
        self.keys('esc')
        self.require(f'[PROC] Reaped PID={pid}' not in self.log_text(), 'Esc keeps the program')
        self.click_client(tasks, tasks.w - 50, tasks.h - 30)
        self.keys('ret')
        self.wait_line(f'[PROC] Reaped PID={pid} exit=143', since)
        self.click_client(tasks, tasks.w // 2 + 50, 20)       # Load
        time.sleep(2)
        self.park()
        self.screendump('tasks-load')
        self.close_window(tasks)

    def run_test(self):
        self.prepare_disks()
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), 'desktop is usable')
            self.wait_line('[BOOTLOG] Saved')
            self.test_settings()
            smoke.PROGRAMS.update(Terminal='terminal', Tasks='tasks', Files='files', **{'Shut down': 'shut'})  # it speaks English now
            self.test_tasks()
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()
        saved = smoke.mkgemfs('cat', self.disks['data'], '/System.cfg').stdout.decode()
        self.require('dark=1' in saved and 'stone=1' in saved, 'the choices are on the disk')
        self.start_qemu('serial-reboot.log')
        try:
            self.require(self.boot(), 'second start')
            issue, _ = self.watch_screen('sapphire-again', self.blue_and_dark, 10)
            self.require(issue is None, 'after a restart the desktop is still sapphire and dark')
            self.open_program('Files')
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()
        self.check_gemfs('after changing the settings')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--image', default='build/gemos.img')
    parser.add_argument('--out', required=True)
    parser.add_argument('--bpp', type=int, choices=(16, 32), default=32)
    parser.add_argument('--wide', action='store_true', help='1920x1080 in 32 bits')
    args = parser.parse_args()
    config = options(args.out, args.image, args.bpp)
    smoke.set_resolution(*((1920, 1080) if args.wide else (800, 600)))
    if args.wide:
        config.vga_mem = 16
        config.expect_log = ['Resolution: 1920x1080x32']
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    test = ProgramsTest(config)
    try:
        test.run_test()
    except (smoke.SmokeError, OSError) as error:
        print(f'ERROR  {error}')
        return 1
    if not all(ok for ok, _, _ in test.results):
        return 1
    print(f'PROGRAMS: PASS ({len(test.results)} checks, {args.bpp} bpp)')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
