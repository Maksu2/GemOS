#!/usr/bin/env python3
"""Update an older GemOS, install the editor from USB, and exercise RTF in QEMU."""

import argparse
import re
import subprocess
import time
from pathlib import Path

import smoke
from test_photos import PhotoTest
from test_usb_files import options


TITLE = 'Zażółć.rtf'
FONTS = ('SANS', 'SERIF', 'MONO', 'DISPLAY', 'BOOK', 'TYPE', 'CLASSIC', 'OFFICE')
# face, point size, bit flags. Bold=1, italic=2, underline=4, strike=8.
ROWS = (
    ('Zażółć gęślą jaźń', 16, 0),
    ('ĄĆĘŁŃÓŚŹŻ', 24, 1),
    ('Łódź Mono', 20, 2),
    ('Płótno i tekst', 36, 4),
    ('Żółć w księdze', 14, 8),
    ('mały rozmiar', 10, 0),
    ('Łódź', 48, 3),
    ('Dziękuję', 12, 12),
)
NAMES = ('Gem Sans', 'Gem Serif', 'Gem Mono', 'Gem Display',
         'Gem Book', 'Gem Type', 'Gem Classic', 'Gem Office')
FAMILIES = ('fswiss', 'froman', 'fmodern', 'fswiss', 'froman', 'fmodern', 'froman', 'fswiss')
HEADER = r'{\rtf1\ansi\ansicpg1252\deff0\uc1{\fonttbl' + ''.join(
    '{\\f%d\\%s %s;}' % (i, family, name)
    for i, (family, name) in enumerate(zip(FAMILIES, NAMES))) + '}'


def read_runs(raw):
    """Independent, narrow RTF reader for the UI test's Polish document."""
    body = raw.decode('ascii')
    if not body.startswith(HEADER) or not body.endswith('}'):
        raise ValueError('unexpected RTF header or missing final brace')
    body = body[len(HEADER):-1]
    face, size, flags = 0, 16, 0
    cells = []
    while body:
        if body[0] != '\\':
            if body[0] not in '\r\n':
                cells.append((body[0], face, size, flags))
            body = body[1:]
            continue
        control = re.match(r'\\([a-z]+)(-?\d+)? ?', body)
        if not control:
            raise ValueError(body[:40])
        word, arg = control.groups()
        value = int(arg) if arg else None
        body = body[control.end():]
        if word == 'u':
            if not body.startswith('?'):
                raise ValueError('no Unicode fallback')
            cells.append((chr(value & 0xffff), face, size, flags))
            body = body[1:]
        elif word == 'par':
            cells.append(('\n', face, size, flags))
        elif word == 'f':
            face = value
        elif word == 'fs':
            size = value // 2
        elif word in ('b', 'i', 'ul', 'strike'):
            bit = 1 << ('b', 'i', 'ul', 'strike').index(word)
            flags = (flags | bit) if value else (flags & ~bit)
        elif word != 'pard':
            raise ValueError(word)
    return cells


def document():
    """The cells of the test's document: ROWS, the first one struck through."""
    cells = []
    for face, (phrase, pt, flags) in enumerate(ROWS):
        cells.extend((ch, face, pt, flags | (8 if face == 0 else 0)) for ch in phrase)
        if face + 1 < len(ROWS):
            cells.append(('\n', face, pt, flags))
    return cells


def write_runs(cells):
    """An RTF file of these cells, for a disk made on the host."""
    out, style = [HEADER, r'\pard '], None
    for ch, *now in cells:
        if now != style:
            face, size, flags = style = now
            out.append(r'\f%d\fs%d ' % (face, 2 * size))
            out.extend('\\%s%d ' % (word, flags >> bit & 1)
                       for bit, word in enumerate(('b', 'i', 'ul', 'strike')))
        out.append('\\par\n' if ch == '\n' else ch if ch.isascii() else r'\u%d?' % ord(ch))
    return (''.join(out) + '}').encode('ascii')


# userland/richtext/view.rs, in the client area
FONT_MENU, SIZE_MENU = (77, 56), (173, 56)
STYLE_BUTTONS = (230, 262, 294, 326)
SIZES = (10, 12, 14, 16, 20, 24, 36, 48)
PAGE = (56, 78, 520, 388)


class RichTextTest(PhotoTest):
    def key(self, key):
        self.monitor.cmd(f'sendkey {key} 65')
        time.sleep(0.33)

    def type_text(self, text):
        for name in smoke.key_names(text):
            self.monitor.cmd(f'sendkey {name} 55')
            time.sleep(0.35 if 'alt_r' in name else 0.19)

    def click_client(self, window, x, y):
        self.click_at((window.x + x + 1, window.y + y + 1))
        time.sleep(0.27)

    def pick(self, window, menu, row):
        """A row of the menu under one of the two fields."""
        since = len(self.log_text())
        self.click_client(window, *menu)
        found = self.wait_for(lambda log: re.search(r'\[MENU\] Context ' + smoke.Window.GEOMETRY, log[since:]), 10)
        self.require(found, 'the menu opened')
        menu = smoke.Window.parse(found)
        time.sleep(0.2)
        self.click_at((menu.x + 40, menu.y + 20 + 28 * row))
        time.sleep(0.3)

    def close_window(self, window):
        self.pointer.move_to(window.close_button())
        self.pointer.click()
        time.sleep(0.45)

    def rich_window(self, since):
        self.wait_line('[RICHTEXT] Loaded eight fonts', since)
        line = self.require_match(since)
        pid, window = line[1], smoke.Window.parse(line)
        self.require(self.check_window_drawn('Rich Text', window, 'richtext-open-' + pid),
                     'Rich Text fits its desktop window')
        issue, _ = self.watch_screen('richtext-ready-' + pid,
                                     lambda im: None if min(im.logical_rgb((window.x + 20, window.y + 150)))
                                     >= 0xF0 else 'document has not drawn', 12)
        self.require(issue is None, 'Rich Text painted the document canvas')
        return pid, window

    def require_match(self, since):
        # No other hosted app is started while waiting for this canvas.
        line = self.wait_for(lambda log: re.search(
            r'\[WINDOW\] Opened PID=(\d+) handle=\d+ ' + smoke.Window.GEOMETRY, log[since:]), 12)
        self.require(line, 'Rich Text opened a canvas')
        return line

    def app_start(self):
        since = len(self.log_text())
        self.launch_menu('rich')
        self.wait_line('[PKG] Started /Apps/rich-text/RICHTEXT.ELF', since)
        return self.rich_window(since)

    def home_file(self, files, name):
        self.gemfs_row(files, '/Home', name)

    def region(self, window):
        x, y, w, h = PAGE
        return (window.x + 1 + x, window.y + 1 + y, window.x + 1 + x + w, window.y + 1 + y + h)

    def capture_page(self, window, name):
        self.pointer.move_to(window.title_bar())
        time.sleep(0.45)
        return self.screendump(name).logical_area(self.region(window))

    def format_text(self, window):
        old_flags = 0
        for face, (phrase, pt, flags) in enumerate(ROWS):
            self.pick(window, FONT_MENU, face)
            self.pick(window, SIZE_MENU, SIZES.index(pt))
            for bit, x in enumerate(STYLE_BUTTONS):
                if (flags ^ old_flags) & (1 << bit):
                    self.click_client(window, x, 56)
            self.type_text(phrase)
            if face + 1 < len(ROWS):
                self.key('ret')
            old_flags = flags
        self.key('ctrl-home')
        self.key('shift-end')
        self.key('ctrl-t')
        self.key('ctrl-home')

    def verify_document(self, disk):
        result = smoke.mkgemfs('cat', disk, '/Home/' + TITLE)
        self.require(result.returncode == 0, 'the Polish file name exists on GemFS')
        actual, expected = read_runs(result.stdout), document()
        if actual != expected:
            split = next((i for i, pair in enumerate(zip(actual, expected))
                          if pair[0] != pair[1]), min(len(actual), len(expected)))
            print(f'Expected {expected[split:split+7]} at {split}, got {actual[split:split+7]}',
                  flush=True)
        self.require(actual == expected,
                     'RTF Unicode, all eight fonts, 10–48 pt and all four flags match reference')
        return result.stdout

    def verify_fonts(self, disk):
        sources = Path(__file__).resolve().parent.parent / 'assets' / 'richtext'
        for name in (*(face + '.GFN' for face in FONTS), 'OFL-FONTS.TXT'):
            got = smoke.mkgemfs('cat', disk, '/Apps/rich-text/' + name)
            self.require(got.returncode == 0 and got.stdout == (sources / name).read_bytes(),
                         name + ' installed intact on GemFS')

    def fit_all_faces(self, page):
        y, stride = 0, PAGE[2] * 3
        for face, (phrase, size, _) in enumerate(ROWS):
            h = size + size // 3 + 5
            self.require(not smoke.all_color(page[y * stride:(y + h) * stride], smoke.PAPER_RGB),
                         f'{NAMES[face]} left ink in its line')
            y += h

    def put(self, name, data):
        host = Path(self.out, name)
        host.write_bytes(data)
        result = smoke.mkgemfs('put', self.disks['data'], str(host), '/Home/' + name)
        self.require(result.returncode == 0, 'prepared ' + name)

    def secondary_boot(self, serial):
        self.start_qemu(serial)
        self.require(self.boot() and self.desktop(), 'desktop after restart')
        self.require(all(s in self.log_text() for s in self.args.expect_log),
                     '800x600 color depth matches the requested profile')

    def run_test(self):
        self.prepare_disks()
        disk = self.disks['data']
        package_dir = Path(self.args.image).parent
        self.disks['stick'] = str(Path(self.out, 'both-packages.img'))
        subprocess.run([smoke.MKSTICK, self.disks['stick'], str(package_dir / 'GEMOS.GPK'),
                        str(package_dir / 'RICHTEXT.GPK')], check=True)
        usb = smoke.sha256(self.disks['stick'])
        self.put('Uszkodzony.rtf', (HEADER + r'\f0 \u-10179?').encode())
        self.put('Obcy.rtf', (HEADER + r'\object Odrzuć}').encode('ascii', errors='replace'))
        self.put('Wielki.rtf', b'a' * (1024 * 1024 + 1))
        self.put('Łódź.txt', 'Istniejący plik, żółć\n'.encode())
        version = re.escape(self.new_version)
        prefix = smoke.KERNEL_LBA * smoke.SECTOR
        old = smoke.boot_area(disk)[:prefix]
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), 'old system boots')
            self.wait_line(f'[BOOT] GemOS {smoke.disk_version(self.args.upgrade_from)}\r', 0)
            self.open_versions('two packages')
            self.wait_line('[VERSIONS] USB: 2 package(s), 2 to install', 0)
            self.require(self.versions_key('ret', r'\[PKG\] Installed GemOS ' + version,
                                           'Version Manager installed this GemOS'), 'system updated')
            self.shutdown()
        finally:
            self.stop_qemu()
        self.require(smoke.boot_area(disk)[:prefix] == old, 'the old system leaves MBR and both stages alone')
        self.require(smoke.disk_kernel(disk) == smoke.disk_kernel(self.args.image), 'updated kernel exactly matches the release')
        self.secondary_boot('serial-after-system.log')
        try:
            self.check_upgraded()
            self.open_versions('app package')
            self.wait_line('[VERSIONS] USB: 2 package(s), 1 to install', 0)
            self.require(self.versions_key('ret', r'\[PKG\] Installed rich-text ' + version,
                                           'Version Manager installed Rich Text package'), 'app installed')
            self.verify_fonts(disk)
            self.close_window(self.versions_window)
            pid, window = self.app_start()
            self.format_text(window)
            saved_page = self.capture_page(window, 'Rich-Text-before-reboot')
            since = len(self.log_text())
            self.key('ctrl-s')
            self.sheet('Save as', since)
            self.type_text(TITLE.removesuffix('.rtf'))
            self.key('ret')
            self.wait_line('[RICHTEXT] Saved RTF', since)
            original = self.verify_document(disk)
            self.fit_all_faces(saved_page)
            self.close_window(window)
            self.wait_line(f'[PROC] Reaped PID={pid} exit=0', since)
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()

        self.secondary_boot('serial-after-save.log')
        try:
            files = self.open_explorer()
            since = len(self.log_text())
            self.home_file(files, TITLE)
            pid, window = self.rich_window(since)
            self.wait_line('[RICHTEXT] Opened RTF', since)
            reopened = self.capture_page(window, 'Rich-Text-QEMU')
            self.require(reopened == saved_page, 'formatted top-of-document pixels match after restart')
            since = len(self.log_text())
            self.key('ctrl-shift-s')
            self.sheet('Save as', since)
            self.key('ret')
            time.sleep(0.5)
            self.require('[RICHTEXT] Saved RTF' not in self.log_text()[since:],
                         'Save as waits for confirmation before replacing an existing RTF')
            self.key('esc')
            self.key('esc')
            for name in ('Uszkodzony.rtf', 'Obcy.rtf', 'Wielki.rtf'):
                since = len(self.log_text())
                self.key('ctrl-o')
                self.sheet('Open', since)
                self.key(name[0].lower())
                self.key('ret')
                self.wait_line('[RICHTEXT] Rejected RTF', since)
                self.key('esc')  # the note
                self.require(self.capture_page(window, 'reject-' + name) == reopened,
                             name + ' rejected without replacing the document')
            self.close_window(window)
            self.wait_line(f'[PROC] Reaped PID={pid} exit=0', since)
            pid, _ = self.opened_by(lambda: self.home_file(files, 'Łódź.txt'), 'Editor with Łódź.txt')
            since = len(self.log_text())
            self.key('esc')
            self.ended(pid, 'the plain editor closes', since)
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()
        self.require(self.verify_document(disk) == original, 'the RTF bytes are unchanged after reopen')
        data = smoke.mkgemfs('cat', disk, '/Home/Łódź.txt')
        self.require(data.returncode == 0 and data.stdout == 'Istniejący plik, żółć\n'.encode(),
                     'the pre-upgrade UTF-8 file is unchanged')
        self.require(smoke.sha256(self.disks['stick']) == usb, 'USB image is unchanged')
        self.check_upgrade_files()
        self.check_gemfs('after the RTF tests')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--image', default='build/gemos.img')
    parser.add_argument('--upgrade-from', required=True, metavar='IMAGE',
                        help='a system disk of an older GemOS')
    parser.add_argument('--out', required=True)
    parser.add_argument('--bpp', choices=(16, 32), type=int, default=32)
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    config = options(args.out, args.image, args.bpp)
    config.upgrade_from = args.upgrade_from
    config.timeout = 300
    test = RichTextTest(config)
    test.run_test()
    if not all(ok for ok, _, _ in test.results):
        return 1
    print(f'RICH TEXT: PASS ({len(test.results)} checks, {args.bpp} bpp)')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
