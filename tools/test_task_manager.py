#!/usr/bin/env python3
"""Exercise real Task Manager graphs under timed CPU, RAM and ATA load."""

import argparse
import re
from pathlib import Path

import smoke
from test_laptop import LaptopTest
from test_usb_files import options


# The rightmost pixel of each series is the latest one-second sample.
CPU = (72, (0xB4, 0x54, 0x36))
RAM = (184, (0x38, 0x6B, 0x52))
READ = (296, (0x29, 0x5D, 0x83))
WRITE = (296, (0xA0, 0x4B, 0x32))


def chart(window, series):
    top, color = series
    if smoke.REDESIGN_UI:
        resource = {72: 0, 184: 1, 296: 2}[top]
        return (window.x + 136, window.y + smoke.CLIENT_TOP + 66 + resource * 66,
                window.x + 198, 33, (0xb4, 0x44, 0x1a) if series == CPU else color)
    return window.x + 291, window.y + smoke.CLIENT_TOP + top, window.x + window.w - 17, 68, color


def latest(image, window, series):
    _, y, right, rows, color = chart(window, series)
    return next((round((rows - 1 - row) * 67 / (rows - 1)) for row in range(rows)
                 if image.logical_rgb((right - 1, y + row)) == color), None)


def max_height(image, window, series):
    x, y, right, rows, color = chart(window, series)
    return next((round((rows - 1 - row) * 67 / (rows - 1)) for row in range(rows)
                 if smoke.has_color(image.logical_area((x, y + row, right, y + row + 1)), color)),
                None)


class TaskManagerTest(LaptopTest):
    def phase(self, text):
        self.wait_line('[TASKLOAD] ' + text)

    def check_sample(self, window, shot, condition, description):
        matched = None

        def problem(image):
            nonlocal matched
            if not condition(image):
                return str([latest(image, window, s) for s in (CPU, RAM, READ, WRITE)])
            matched = image
            return None

        issue, elapsed = self.watch_screen(shot, problem, 14)
        self.require(issue is None, description + (' (last chart heights: ' + issue + ')'
                                                    if issue else f' ({elapsed:.1f} s)'))
        return matched

    def start_probe(self):
        files = self.open_explorer()
        disk = smoke.load_mkgemfs().GemFS(self.disks['data'])
        try:
            names = [entry[4] for entry in disk.entries(disk.resolve('/Home'))]
        finally:
            disk.close()
        point = smoke.explorer_entry(files, names.index('Task-load.ELF'))
        self.pointer.move_to(point)
        self.pointer.double_click()
        self.phase('Idle')
        pid = self.require(re.search(r'\[PROC\] Spawned PID=(\d+) /Home/Task-load.ELF', self.log_text()),
                           'Files launched Task-load.ELF')
        self.close_window(files)
        return pid[1]

    def run_test(self, binary):
        self.prepare_disks()
        disk = self.disks['data']
        self.require(smoke.mkgemfs('mkdir', disk, '/Home').returncode == 0, 'test Home exists')
        source = Path(self.out, 'read.bin')
        source.write_bytes(smoke.random_bytes(512 * 1024, 0x081))
        for host, destination in ((source, 'Task-read.bin'), (binary, 'Task-load.ELF')):
            self.require(smoke.mkgemfs('put', disk, str(host), '/Home/' + destination).returncode == 0,
                         f'installed {destination} on the test disk')
        self.start_qemu()
        try:
            self.require(self.boot() and self.desktop(), 'desktop is usable')
            self.require(all(s in self.log_text() for s in self.args.expect_log), 'video mode matches profile')
            pid = self.start_probe()
            tasks = self.system_window('Task Manager', 3)
            self.require(tasks.inside(self.work_area()), 'both tabs fit the desktop work area')
            self.click_client(tasks, 160, 22)

            def level(image, series):
                value = latest(image, tasks, series)
                return -1 if value is None else value

            idle = self.check_sample(tasks, 'performance-idle',
                                     lambda i: 0 <= level(i, CPU) <= 6 and level(i, RAM) >= 0
                                     and level(i, WRITE) == 0,
                                     'idle CPU is at most 9% and idle ATA write rate is zero')
            idle_ram = level(idle, RAM)
            capacity = ((tasks.x + 21, tasks.y + 309, tasks.x + 140, tasks.y + 335)
                        if smoke.REDESIGN_UI else
                        (tasks.x + 21, tasks.y + 377, tasks.x + 277, tasks.y + 402))
            idle_capacity = idle.logical_area(capacity)

            # The test console can be under the Task Manager: selecting its
            # dock icon brings it forward, without changing the test program.
            self.pointer.move_to((449, 578) if smoke.REDESIGN_UI else (41, 584))
            self.pointer.click()
            self.monitor.cmd('sendkey ret')
            self.phase('100% CPU and 8 MiB allocated')
            self.pointer.move_to(tasks.title_bar())
            self.pointer.click()
            self.check_sample(tasks, 'performance-full',
                              lambda i: level(i, CPU) >= 60 and level(i, RAM) >= idle_ram + 3,
                              'CPU reaches at least 90% and RAM rises by about 5 percentage points')
            self.click_client(tasks, 45, 22)
            self.screendump('processes-full')
            self.click_client(tasks, 160, 22)

            self.phase('50% CPU (200 ms on, 200 ms off)')
            self.check_sample(tasks, 'performance-half', lambda i: 23 <= level(i, CPU) <= 44,
                              '200 ms on / 200 ms off produces 35–66% CPU in a one-second sample')
            self.phase('Read only')
            self.check_sample(tasks, 'performance-read', lambda i: level(i, READ) >= 10 and level(i, WRITE) <= 2,
                              'reading the fixture draws a read rate above the idle write rate')
            self.phase('Write (first pass grows GemFS by 512 KiB)')
            self.check_sample(tasks, 'performance-write',
                              lambda i: level(i, WRITE) >= 10 and i.logical_area(capacity) != idle_capacity,
                              'writing changes the write rate and occupied-capacity text')
            self.phase('Done, 8 MiB released')
            self.wait_line(f'[PROC] Reaped PID={pid} exit=0')
            self.check_sample(tasks, 'performance-history',
                              lambda i: abs(level(i, RAM) - idle_ram) <= 2 and 0 <= level(i, CPU) <= 6
                              and level(i, WRITE) == 0 and (max_height(i, tasks, CPU) or 0) >= 60
                              and (max_height(i, tasks, READ) or 0) >= 10
                              and (max_height(i, tasks, WRITE) or 0) >= 10,
                              'CPU and RAM return to idle, with both ATA rates and the CPU peak in history')
            self.close_window(tasks)
            self.test_tasks()
            self.scan_log()
            self.shutdown()
        finally:
            self.stop_qemu()
        saved = smoke.mkgemfs('cat', disk, '/Home/Task-written.bin')
        self.require(saved.returncode == 0 and saved.stdout == source.read_bytes(),
                     'the copied 512 KiB on GemFS match the test fixture exactly')
        self.check_gemfs('after the performance test')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--image', default='build/gemos.img')
    parser.add_argument('--probe', default='build/taskload.elf')
    parser.add_argument('--out', required=True)
    parser.add_argument('--bpp', choices=(16, 32), type=int, default=32)
    args = parser.parse_args()
    smoke.set_resolution(800, 600)
    if args.bpp == 16:
        smoke.COLOR_BITS = (5, 6, 5)
    test = TaskManagerTest(options(args.out, args.image, args.bpp))
    test.run_test(args.probe)
    if not all(ok for ok, _, _ in test.results):
        return 1
    print(f'TASK MANAGER: PASS ({len(test.results)} checks, {args.bpp} bpp)')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
