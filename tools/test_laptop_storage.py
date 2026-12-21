#!/usr/bin/env python3
"""Exercise the persisted wallpaper and bounded last-boot log in QEMU."""

import argparse
import re
from pathlib import Path

import smoke
from test_laptop import LaptopTest
from test_usb_files import options


def fixture(path):
    """Unlike a stretched image, a 16:9 cover crop loses the border bands."""
    colors = ((140, 44, 120), (224, 48, 32), (64, 192, 32),
              (32, 80, 224), (224, 176, 64), (28, 120, 108))

    def source_color(x, y):
        if y < 100:
            return colors[0]
        if y >= 500:
            return colors[5]
        return colors[(1 if y < 300 else 3) + (x >= 400)]

    pixels = b"".join(bytes(source_color(0, y)) * 400 + bytes(source_color(799, y)) * 400
                      for y in range(600))
    smoke.write_png(str(path), 800, 600, pixels)
    width, height = smoke.SCREEN_SIZE
    ui = smoke.UI_SCALE
    scale = min(800 / width, 600 / height)
    left = (800 - scale * width) * 0.5
    top = (600 - scale * height) * 0.5
    expected = {}
    for y in (55, 185, height // ui - 50):
        for x in (25, width // ui - 25):
            expected[x, y] = source_color(int(left + scale * x * ui),
                                          int(top + scale * y * ui))
    return expected


PATH = '/Home/wallpaper.png'
LOG = '/Boot log.txt'
OLD_LOG = b'An older boot log replaced by the next successful start.\n'


class StorageTest(LaptopTest):
    def fill_disk(self):
        module = smoke.load_mkgemfs()
        fs = module.GemFS(self.disks['data'], writable=True)
        try:
            free = sum(not fs.used(i) for i in range(fs.data_start, fs.total))
            blocks = free
            while blocks + (blocks > module.DIRECT) + (
                1 + module.double_tables(blocks) if blocks > module.DOUBLE_START else 0
            ) > free:
                blocks -= 1
            fs.put('/Filled.bin', bytes(module.BLOCK * blocks))
            left = sum(not fs.used(i) for i in range(fs.data_start, fs.total))
            if left:
                fs.put('/Tail.bin', bytes(left * module.BLOCK))
            self.require(not any(not fs.used(i) for i in range(fs.data_start, fs.total)),
                         'fixture fills every available GemFS block')
        finally:
            fs.close()

    def prior_log(self):
        fs = smoke.load_mkgemfs().GemFS(self.disks['data'], writable=True)
        try:
            fs.put(LOG, OLD_LOG, flags=1)
        finally:
            fs.close()

    def log_bytes(self):
        cat = smoke.mkgemfs('cat', self.disks['data'], LOG)
        self.require(cat.returncode == 0, 'last boot log can be read on the host')
        return cat.stdout

    def verify_saved_log(self):
        log = self.log_bytes()
        version = re.search(r'(?m)^\[BOOT\] GemOS (\d+\.\d+\.\d+[^\r\n]*)', self.log_text())
        banner = f'[BOOT] GemOS {version.group(1)}\n'.encode()
        self.require(0 < len(log) <= 16 * 1024 and log.count(banner) == 1
                     and b'[BOOT] Window Manager Active' in log and OLD_LOG not in log,
                     'exactly one current boot log, at most 16 KiB')

    def set_wallpaper(self):
        files = self.open_explorer()
        since = len(self.log_text())
        self.pointer.move_to(smoke.explorer_entry(files, 0))
        self.pointer.double_click()
        self.wait_line('[PHOTOS] Opened image', since)
        pattern = r'\[WINDOW\] Opened PID=\d+ handle=\d+ ' + smoke.Window.GEOMETRY
        opened = self.require(self.wait_for(lambda log: re.search(pattern, log[since:]), 10),
                              'Files opens the wallpaper picture in Photos')
        photos = smoke.Window.parse(opened)
        self.click_client(photos, 524, 435)
        self.wait_line('[WALLPAPER] Set and saved', since)
        self.close_window(photos)
        self.close_window(files)

    def verify_pixels(self, shot, expected):
        self.pointer.move_to((390, 12))

        def mismatch(image):
            for point, color in expected.items():
                seen = image.logical_rgb(point)
                if smoke.rounded(seen) != smoke.rounded(color):
                    return f'{point}: {seen}, expected {color}'
            return None

        problem, _ = self.watch_screen(shot, mismatch, 6)
        self.require(problem is None, shot + ': reference pixels match' +
                     (f' ({problem})' if problem else ''))

    def verify_crystal(self, shot):
        """The crystal of the built-in wallpaper, centred above the taskbar
        (kernel/gui/default_wallpaper.c). Its shape is given for 800x600."""
        self.pointer.home()
        self.pointer.move_to((320, 12))
        image = self.screendump(shot)
        work = image.height - smoke.DOCK_HEIGHT * smoke.UI_SCALE
        scale = max(image.width / 800, work / 556)
        cx, cy = image.width // 2, work // 2
        colors = {smoke.rounded(bytes.fromhex(color)) for color in
                  ('3b536b', '32475c', '2d4055', '2b3d51', '384f67', '283a4c')}
        reach = int(150 * scale)
        points = [(x, y) for y in range(cy - reach, cy + reach) for x in range(cx - reach, cx + reach)
                  if smoke.rounded(image.rgb(x, y)) in colors]
        self.require(points, 'the crystal is on the screen')
        actual = (min(x for x, _ in points) - cx, min(y for _, y in points) - cy,
                  max(x for x, _ in points) - cx + 1, max(y for _, y in points) - cy + 1)
        expected = tuple(round(v * scale) for v in (-137.5, -128, 137.5, 97))
        self.require(all(abs(a - b) <= 3 for a, b in zip(actual, expected)),
                     f'{image.width}x{image.height}: crystal at {actual}, expected {expected}')

    def persist(self):
        self.prepare_disks()
        self.prior_log()
        picture = Path(self.out, 'wallpaper-fixture.png')
        expected = fixture(picture)
        disk = self.disks['data']
        smoke.mkgemfs("mkdir", disk, "/Home")
        result = smoke.mkgemfs('put', disk, str(picture), PATH)
        self.require(result.returncode == 0, 'host photo fixture is on GemFS')
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), 'boots to the default wallpaper')
            self.wait_line('[BOOTLOG] Saved /Boot log.txt')
            self.verify_crystal('builtin-wallpaper')
            self.set_wallpaper()
            self.verify_pixels('wallpaper-set', expected)
            self.shutdown()
        finally:
            self.stop_qemu()
        self.verify_saved_log()

        self.prior_log()
        self.start_qemu('serial-reboot.log')
        try:
            self.require(self.boot(), 'reboots to the desktop')
            self.wait_line('[BOOTLOG] Saved /Boot log.txt')
            self.wait_line('[WALLPAPER] Restored')
            self.pointer.home()
            self.verify_pixels('wallpaper-reboot', expected)
            settings = self.system_window('Wallpaper', 5)
            self.click_client(settings, 180, 100)
            self.wait_line('[WALLPAPER] Default restored')
            self.close_window(settings)
            default = {point: smoke.DESKTOP_RGB for point in expected}
            self.verify_pixels('wallpaper-default', default)
            self.shutdown()
        finally:
            self.stop_qemu()
        self.verify_saved_log()
        cleared = smoke.mkgemfs('cat', disk, '/Wallpaper.cfg')
        self.require(cleared.returncode == 0 and not cleared.stdout, 'reset persists on GemFS')
        self.require(smoke.mkgemfs('cat', disk, PATH).stdout == picture.read_bytes(),
                     'wallpaper source is intact')

        # Simulate a source that moves away between boots.
        fs = smoke.load_mkgemfs().GemFS(disk, writable=True)
        try:
            fs.put('/Wallpaper.cfg', b'/Home/moved.png', flags=1)
        finally:
            fs.close()
        self.start_qemu('serial-moved-image.log')
        try:
            self.require(self.boot() and self.desktop(), 'missing source uses the default wallpaper')
            self.wait_line('[WALLPAPER] Image unavailable; using current background')
            self.shutdown()
        finally:
            self.stop_qemu()
        self.check_gemfs('after wallpaper tests')

    def unavailable(self, scenario):
        self.args.no_data_disk = scenario == 'missing'
        self.prepare_disks()
        disk = self.disks['data']
        if scenario != 'missing':
            smoke.mkgemfs('mkdir', disk, '/Home')
            self.prior_log()
        if scenario == 'full':
            self.fill_disk()
        if scenario == 'readonly':
            config = Path(self.out, 'refuse-writes.conf')
            config.write_text('[inject-error]\nevent = "write_aio"\n'
                              'errno = "30"\nimmediately = "on"\n')
            self.args.boot_write_fault = str(config)
        original = smoke.sha256(disk)
        status = {'missing': 'No mounted GemFS; skipped',
                  'full': 'GemFS full; skipped',
                  'readonly': 'Save skipped: disk error'}[scenario]
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), 'boots even when the log cannot be saved')
            self.wait_line('[BOOTLOG] ' + status)
            self.test_hardware()
            self.shutdown()
            self.require(self.log_text().count('[BOOTLOG]') == 1, 'save considered once, no retries')
        finally:
            self.stop_qemu()
        self.require(smoke.sha256(disk) == original, 'disk image unchanged')
        if scenario != 'missing':
            self.require(self.log_bytes() == OLD_LOG, 'original boot log preserved')
            self.check_gemfs('after unavailable log test')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--image', default='build/gemos.img')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--bpp', type=int, choices=(16, 32), default=32)
    parser.add_argument('--wide', action='store_true', help='use 1920x1080 at 32 bpp')
    parser.add_argument('scenario', choices=('persist', 'missing', 'full', 'readonly'))
    args = parser.parse_args()
    config = options(str(args.out), args.image, args.bpp)
    if args.wide and args.bpp != 32:
        parser.error("the 1920x1080 profile uses 32 bpp")
    resolution = (1920, 1080) if args.wide else (800, 600)
    smoke.set_resolution(*resolution)
    if args.wide:
        config.vga_mem = 16
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    test = StorageTest(config)
    if args.scenario == 'persist':
        test.persist()
    else:
        test.unavailable(args.scenario)
    test.require(all(ok for ok, _, _ in test.results), 'wallpaper and log storage checks')
    print(f'STORAGE: PASS ({args.scenario}, {args.bpp} bpp)')


if __name__ == '__main__':
    main()
