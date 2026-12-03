#!/usr/bin/env python3
"""Polish PS/2 input, Unicode cells, editing and persistent GemFS names."""

import argparse
import re
import time
from pathlib import Path

import smoke
from test_photos import PhotoTest
from test_usb_files import options


LETTERS = 'ąćęłńóśźż ĄĆĘŁŃÓŚŹŻ ?'
DOC = 'Zażółć.txt'
TEXT = LETTERS + '\nAźC\nZażółć gęślą jaźń'
MALFORMED = 'Uszkodzony.txt'
BAD = 'Łódź'.encode() + b'\xc0\xaf\xed\xa0\x80\xff\r\n'
REPAIRED = 'Łódź??????\n'.encode()


class PolishTest(PhotoTest):
    def type_text(self, text):
        for key in smoke.key_names(text):
            self.monitor.cmd(f'sendkey {key} 65')
            time.sleep(0.3)

    def check_glyphs(self, window, row, col, shot):
        self.pointer.move_to(window.title_bar())
        glyphs = []

        def first_unpainted(image):
            glyphs.clear()
            for i in range(len(LETTERS)):
                x = window.x + 9 + (col + i) * 8
                y = window.y + 35 + row * 15
                glyphs.append(image.logical_area((x, y, x + 8, y + 12)))
            for char, data in zip(LETTERS, glyphs):
                if char != ' ' and smoke.all_color(data, smoke.DESKTOP_RGB):
                    return f'{char} has no inked pixel'
            return None

        problem, _ = self.watch_screen(shot, first_unpainted, self.args.app_timeout)
        self.require(problem is None, f'{shot}: ' +
                     (problem or 'every letter occupies one inked cell'))
        self.require(len(set(glyphs)) == len(LETTERS) - 1,
                     f'{shot}: 18 distinct Polish glyphs and the question mark')
        return glyphs

    def read_file(self, name, data):
        found = smoke.mkgemfs('cat', self.disks['data'], '/Home/' + name)
        self.require(found.returncode == 0, f'{name} exists')
        self.require(found.stdout == data,
                     f'bytes of {name} match reference (found {found.stdout!r})')

    def close_editor(self, pid):
        since = len(self.log_text())
        self.key('esc')
        self.require(self.editor_ended(pid, 'saved editor closes', since), 'editor reaped')

    def open_editor_file(self, window, name):
        return self.start_editor(lambda: self.gemfs_row(window, '/Home', name), name)

    def run_test(self):
        self.prepare_disks()
        disk = self.disks['data']
        host = Path(self.out, 'invalid.txt')
        host.write_bytes(BAD)
        smoke.mkgemfs('mkdir', disk, '/Home')
        self.require(smoke.mkgemfs('put', disk, str(host), '/Home/' + MALFORMED).returncode == 0,
                     'fixture contains malformed UTF-8 and CRLF')
        marker = Path(self.out, 'legacy.txt')
        marker.write_bytes(b'Existing ASCII document\n')
        self.require(smoke.mkgemfs('put', disk, str(marker), '/Home/Legacy.txt').returncode == 0,
                     'legacy fixture created')
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), 'Polish test reached the desktop')
            pid, editor = self.editor_from_menu()
            self.require(pid, 'editor opened through Apps')
            self.type_text(LETTERS)
            self.type_text('\nAąBćC')
            for key in ('left', 'left', 'delete', 'backspace', 'shift-left'):
                self.key(key)
            self.type_text('ź')
            self.key('ctrl-z')
            self.key('ctrl-y')
            self.key('end')
            self.type_text('\nZażółć gęślą jaźń')
            self.key('ctrl-s')
            self.type_text(DOC)
            self.key('ret')
            self.read_file(DOC, TEXT.encode())
            editor_glyphs = self.check_glyphs(editor, 2, 2, 'Polish-Editor')
            self.close_editor(pid)

            files = self.open_explorer()
            since = len(self.log_text())
            self.explorer_context_action(smoke.explorer_entry(files, 7), 2, 0, 'Polish-Files-menu')
            self.type_text('Łąąka')
            for key in ('left', 'left', 'backspace', 'ret'):
                self.key(key)
            self.require(self.wait_for(lambda log: '/Home/Łąka' in log[since:] or
                                      smoke.mkgemfs('ls', disk, '/Home/Łąka').returncode == 0, 8),
                         'Files creates Łąka after removing one UTF-8 letter')
            self.screendump('Polish-Files')

            pid, editor = self.open_editor_file(files, MALFORMED)
            self.require(pid, 'malformed file opens for repair')
            self.key('ctrl-s')
            self.close_editor(pid)
            self.read_file(MALFORMED, REPAIRED)

            since = len(self.log_text())
            self.pointer.home()
            self.pointer.move_to(smoke.MENU_APPS)
            self.pointer.click()
            time.sleep(0.3)
            self.pointer.move_to(smoke.menu_item(130, 1))
            self.pointer.click()
            match = self.wait_for(lambda log: re.search(r'\[CONSOLE\] Opened PID=(\d+)', log[since:]), 10)
            self.require(match, 'Terminal opens through Apps')
            terminal = self.console_window(match.group(1))
            self.type_text('echo ' + LETTERS + 'ą')
            self.key('backspace')
            self.key('ret')
            # First transcript line is the initial hint, then the command and its output.
            self.check_glyphs(terminal, 4, 2, 'Polish-Terminal')
            self.key('esc')
            self.wait_line(f'[PROC] Reaped PID={match.group(1)} exit=0', since)
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()

        self.start_qemu('serial-reboot.log')
        try:
            self.require(self.boot() and self.desktop(), 'desktop after reboot')
            files = self.open_explorer()
            pid, editor = self.open_editor_file(files, DOC)
            self.require(pid, 'Files opens Zażółć.txt after reboot')
            self.require(self.check_glyphs(editor, 2, 2, 'Polish-After-Reboot') == editor_glyphs,
                         'the 18 glyphs have identical pixels after reopening')
            self.close_editor(pid)
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()
        self.read_file(DOC, TEXT.encode())
        self.read_file(MALFORMED, REPAIRED)
        self.read_file('Legacy.txt', b'Existing ASCII document\n')
        self.check_gemfs('after Polish files test')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bpp', choices=(16, 32), type=int, default=32)
    parser.add_argument('--image', default='build/gemos.img')
    parser.add_argument('--out', required=True)
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    test = PolishTest(options(args.out, args.image, args.bpp))
    test.run_test()
    if not all(ok for ok, _, _ in test.results):
        return 1
    print(f'POLISH: PASS ({len(test.results)} checks, {args.bpp} bpp)')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
