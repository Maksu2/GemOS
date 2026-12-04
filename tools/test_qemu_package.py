#!/usr/bin/env python3
"""Start an extracted GemOS launcher twice and check its GemFS disk."""

import argparse
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import traceback
import zipfile

from package_qemu import PACKAGES
import smoke


PLATFORM = {"darwin": "Apple-Silicon", "win32": "Windows-x64", "linux": "Linux"}
FOLDER = "Release Test"


def unpack_launcher(packages, directory):
    platform = PLATFORM[sys.platform]
    archives = list(packages.glob(f"GemOS-{platform}-*.zip"))
    if len(archives) != 1:
        raise smoke.SmokeError(f"Expected one archive for {platform} in {packages}")
    filename = PACKAGES[platform]
    with zipfile.ZipFile(archives[0]) as archive:
        if archive.namelist() != [filename]:
            raise smoke.SmokeError(f"Expected a single launcher in {archives[0].name}")
        launcher = Path(archive.extract(filename, directory))
        if os.name != "nt":
            launcher.chmod(archive.getinfo(filename).external_attr >> 16 & 0o777)
    return launcher


def monitor_wrapper(directory):
    """Connect QEMU to the test's already-bound loopback monitor."""
    if os.name == "nt":
        wrapper = directory / "qemu-monitor.cmd"
        wrapper.write_bytes(
            b'@echo off\r\n'
            b'"%GEMOS_TEST_PYTHON%" "%GEMOS_TEST_SCRIPT%" --stdio-bridge %*\r\n'
            b'exit /b %ERRORLEVEL%\r\n')
    else:
        wrapper = directory / "qemu-monitor.sh"
        wrapper.write_text(
            '#!/bin/bash\n'
            'exec "$GEMOS_TEST_QEMU" "$@" -display none '
            '-monitor "tcp:127.0.0.1:$GEMOS_TEST_PORT,server=off" '
            '-serial "file:$GEMOS_TEST_SERIAL"\n', encoding="ascii")
        wrapper.chmod(0o755)
    return wrapper


def stdio_bridge(qemu_args):
    """Relay the Windows QEMU monitor over pipes owned by the test."""
    qemu = os.environ["GEMOS_TEST_QEMU"]
    address = ("127.0.0.1", int(os.environ["GEMOS_TEST_PORT"]))
    command = [qemu, *qemu_args, "-display", "none", "-monitor", "stdio",
               "-serial", f"file:{os.environ['GEMOS_TEST_SERIAL']}"]
    print(f"Starting QEMU monitor over stdio: {subprocess.list2cmdline(command)}",
          file=sys.stderr, flush=True)
    # Leave QEMU stderr on the launcher log. Only HMP data travels on stdout.
    with socket.create_connection(address, timeout=10) as peer, subprocess.Popen(
        command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
    ) as process:
        peer.settimeout(None)
        monitor_closed = threading.Event()

        def forward_replies():
            try:
                while reply := process.stdout.read1(4096):
                    peer.sendall(reply)
            except OSError:
                pass  # The parent already closed its end of the monitor.
            finally:
                monitor_closed.set()
                try:
                    peer.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass

        replies = threading.Thread(target=forward_replies)
        replies.start()
        try:
            while request := peer.recv(4096):
                process.stdin.write(request)
                process.stdin.flush()
        except (BrokenPipeError, ConnectionResetError):
            pass  # The monitor can close during a guest shutdown.
        except OSError:
            if not monitor_closed.is_set():
                raise
        finally:
            try:
                process.stdin.close()
            except BrokenPipeError:
                pass
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
            replies.join(timeout=5)
    return process.returncode


class PackageMonitor(smoke.Monitor):
    def __init__(self, listener, process, timeout):
        deadline = time.monotonic() + timeout
        listener.settimeout(0.25)
        while True:
            try:
                self.sock, _ = listener.accept()
                break
            except TimeoutError:
                if process.poll() is not None:
                    raise smoke.SmokeError(
                        f"QEMU launcher exited with status {process.returncode} before connecting"
                    ) from None
                if time.monotonic() >= deadline:
                    raise smoke.SmokeError("QEMU did not connect to the loopback monitor") from None
        try:
            self.sock.settimeout(15.0)
            self._read_until_prompt()
        except BaseException:
            self.sock.close()
            raise


def stop_launcher(run):
    if run.monitor is not None:
        with run.monitor.sock as sock:
            try:
                sock.sendall(b"quit\n")
            except OSError:
                pass  # GemOS may already have powered off.
    process = run.qemu
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        if os.name == "nt":
            # Terminate this test's CMD, PowerShell and QEMU together. Killing
            # only CMD would leave QEMU holding the image and working directory.
            result = subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                                    capture_output=True, text=True, timeout=15)
            if result.returncode and process.poll() is None:
                raise smoke.SmokeError(f"Could not stop launcher {process.pid}: "
                                       f"{result.stderr.strip() or result.stdout.strip()}")
        else:
            process.kill()
        process.wait(timeout=10)


def boot_package(launcher, environment, output, disk, create_folder):
    output.mkdir(parents=True, exist_ok=True)
    args = argparse.Namespace(out=str(output), timeout=240, boot_timeout=90,
                              app_timeout=60, no_acpi=False, no_data_disk=False,
                              data_disk="gemfs")
    run = smoke.Smoke(args)
    run.disks["data"] = str(disk)
    command = ["cmd.exe", "/d", "/c", "call", launcher.name] if os.name == "nt" else [str(launcher)]
    log_path = output / "launcher.log"
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener, log_path.open("wb") as log:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        run.qemu = subprocess.Popen(
            command, cwd=launcher.parent, stdin=subprocess.DEVNULL,
            stdout=log, stderr=subprocess.STDOUT,
            env=dict(environment, GEMOS_TEST_PORT=str(listener.getsockname()[1]),
                     GEMOS_TEST_SERIAL=run.serial_log))
        passed = False
        try:
            run.monitor = PackageMonitor(listener, run.qemu, timeout=90)
            run.pointer = smoke.Pointer(run.monitor)
            if not run.boot() or "[GemFS] Mounted GemFS" not in run.log_text():
                raise smoke.SmokeError("GemOS did not reach the desktop with the packaged disk")
            if not run.desktop():
                raise smoke.SmokeError("the packaged desktop was not ready for menu input")
            if create_folder:
                explorer = run.open_explorer()
                run.explorer_new_folder(explorer)
                run.explorer_name_screen(explorer, "new-folder", "name field opens")
                run.type_text(FOLDER + "\n")
                run.explorer_name_screen(explorer, "saved", "named folder saved", editing=False)
            run.shutdown()
            run.check_gemfs("after shutdown")
            listing = smoke.mkgemfs("ls", str(disk), smoke.EXPLORER_HOME)
            run.check(listing.returncode == 0 and (FOLDER + "/").encode() in listing.stdout,
                      "the created folder is present on the data disk")
            if not all(result[0] for result in run.results):
                raise smoke.SmokeError("packaged launcher test failed")
            passed = True
        except (OSError, smoke.SmokeError):
            if run.monitor:
                run.save_diagnostics()
            raise
        finally:
            try:
                stop_launcher(run)
            finally:
                if not passed:
                    launcher_log = log_path.read_bytes()[-2400:].decode(errors="replace").strip()
                    if launcher_log:
                        print(launcher_log, file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--packages", type=Path, default=Path("build/release"))
    parser.add_argument("--out", type=Path, default=Path("build/package-smoke"))
    args = parser.parse_args()

    if sys.platform not in PLATFORM:
        parser.error("the launcher test supports macOS, Windows, and Linux")
    qemu = next((path for name in (os.environ.get("QEMU"), "qemu-system-i386", "qemu-system-x86_64")
                 if name and (path := shutil.which(name))), None)
    if qemu is None:
        parser.error("install QEMU or set QEMU to the x86 emulator's path")
    if os.name == "nt":
        version = subprocess.run([qemu, "--version"], stdin=subprocess.DEVNULL,
                                 capture_output=True, text=True, timeout=15,
                                 creationflags=subprocess.CREATE_NO_WINDOW)
        print(f"Windows QEMU: {qemu}\n{version.stdout.strip()}", flush=True)
        if version.returncode:
            raise smoke.SmokeError(f"QEMU --version returned {version.returncode}: "
                                   f"{version.stderr.strip()}")

    with tempfile.TemporaryDirectory(prefix="gemos-package-test-") as temporary:
        directory = Path(temporary)
        data_directory = directory / "saved data, GemOS"
        disk = data_directory / "gemos.img"
        launcher = unpack_launcher(args.packages, directory)
        env = dict(os.environ, QEMU=str(monitor_wrapper(directory)),
                   GEMOS_TEST_QEMU=qemu, GEMOS_QEMU_DIR=str(data_directory),
                   GEMOS_TEST_PYTHON=sys.executable, GEMOS_TEST_SCRIPT=str(Path(__file__).resolve()))
        boot_package(launcher, env, args.out / "first", disk, create_folder=True)
        saved = smoke.gemfs_content(disk)
        boot = smoke.boot_area(disk)
        boot_package(launcher, env, args.out / "second", disk, create_folder=False)
        if saved != smoke.gemfs_content(disk) or boot != smoke.boot_area(disk):
            raise smoke.SmokeError("the second start changed saved files or the boot area")
    print(f"PACKAGE: PASS ({PLATFORM[sys.platform]})")


if __name__ == "__main__":
    try:
        if sys.argv[1:2] == ["--stdio-bridge"]:
            sys.exit(stdio_bridge(sys.argv[2:]))
        main()
    except (OSError, smoke.SmokeError) as error:
        traceback.print_exception(error)
        if os.environ.get("GITHUB_ACTIONS") == "true":
            message = str(error).replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
            print(f"::error::{message}")
        sys.exit(1)
