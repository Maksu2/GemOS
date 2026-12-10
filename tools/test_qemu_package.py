#!/usr/bin/env python3
"""Start an extracted GemOS launcher twice and check its GemFS disk."""

import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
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
    """Add a loopback monitor and serial log to the real QEMU invocation."""
    wrapper = directory / "qemu-monitor.sh"
    wrapper.write_text(
        '#!/bin/bash\n'
        'exec "$GEMOS_TEST_QEMU" "$@" -display none '
        '-monitor "tcp:127.0.0.1:$GEMOS_TEST_PORT,server=on,wait=off" '
        '-serial "file:$GEMOS_TEST_SERIAL"\n', encoding="ascii")
    wrapper.chmod(0o755)
    return wrapper


@contextmanager
def temporary_package():
    temporary = tempfile.TemporaryDirectory(prefix="gemos-package-test-")
    failed = False
    try:
        yield Path(temporary.name)
    except BaseException:
        failed = True
        raise
    finally:
        try:
            temporary.cleanup()
        except OSError as cleanup:
            if not failed:
                raise
            print(f"Additional temporary directory cleanup error: {cleanup}", file=sys.stderr)


def stop_package(run):
    if os.name != "nt":
        run.stop_qemu()
        return
    if run.monitor:
        try:
            run.monitor.sock.sendall(b"quit\n")
        except OSError:
            pass
        finally:
            run.monitor.close()
    try:
        run.qemu.wait(timeout=10)
    except subprocess.TimeoutExpired:
        # Killing cmd.exe alone leaves the launcher and QEMU holding the disk.
        result = subprocess.run(
            ["taskkill", "/pid", str(run.qemu.pid), "/t", "/f"],
            capture_output=True, text=True, errors="replace", timeout=15)
        run.qemu.wait(timeout=5)
        print(f"Launcher required process-tree cleanup: {result.stdout.strip()} "
              f"{result.stderr.strip()}", file=sys.stderr)



def boot_package(launcher, environment, output, disk, create_folder):
    output.mkdir(parents=True, exist_ok=True)
    args = argparse.Namespace(out=str(output), timeout=240, boot_timeout=90,
                              app_timeout=60, no_acpi=False, no_data_disk=False,
                              data_disk="gemfs")
    run = smoke.Smoke(args)
    run.disks["data"] = str(disk)
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as reservation:
        reservation.bind(("127.0.0.1", 0))
        address = reservation.getsockname()

    command = ["cmd.exe", "/d", "/c", "call", launcher.name] if os.name == "nt" else [str(launcher)]
    with (output / "launcher.log").open("wb") as log:
        run.qemu = subprocess.Popen(
            command, cwd=launcher.parent, stdin=subprocess.DEVNULL,
            stdout=log, stderr=subprocess.STDOUT,
            env=dict(environment, GEMOS_TEST_PORT=str(address[1]),
                     GEMOS_TEST_SERIAL=run.serial_log))
        failed = False
        try:
            run.monitor = smoke.Monitor(address, timeout=90, process=run.qemu)
            run.pointer = smoke.Pointer(run.monitor)
            if not run.boot() or "[GemFS] Mounted GemFS" not in run.log_text():
                raise smoke.SmokeError("GemOS did not reach the desktop with the packaged disk")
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
        except BaseException as error:
            failed = True
            if not isinstance(error, (OSError, smoke.SmokeError)):
                raise
            if run.monitor:
                run.save_diagnostics()
            launcher_log = (output / "launcher.log").read_bytes()[-2400:].decode(errors="replace").strip()
            message = f"{error}\n{launcher_log}" if launcher_log else str(error)
            raise smoke.SmokeError(message) from error
        finally:
            try:
                stop_package(run)
            except (OSError, subprocess.SubprocessError) as cleanup:
                if not failed:
                    raise
                print(f"Additional launcher shutdown error: {cleanup}", file=sys.stderr)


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

    with temporary_package() as directory:
        data_directory = directory / "saved data, GemOS"
        disk = data_directory / "gemos.img"
        launcher = unpack_launcher(args.packages, directory)
        env = dict(os.environ, QEMU=qemu if os.name == "nt" else str(monitor_wrapper(directory)),
                   GEMOS_TEST_QEMU=qemu, GEMOS_QEMU_DIR=str(data_directory))
        boot_package(launcher, env, args.out / "first", disk, create_folder=True)
        saved = smoke.gemfs_content(disk)
        boot = smoke.boot_area(disk)
        boot_package(launcher, env, args.out / "second", disk, create_folder=False)
        if saved != smoke.gemfs_content(disk) or boot != smoke.boot_area(disk):
            raise smoke.SmokeError("the second start changed saved files or the boot area")
    print(f"PACKAGE: PASS ({PLATFORM[sys.platform]})")


if __name__ == "__main__":
    try:
        main()
    except (OSError, smoke.SmokeError) as error:
        print(error, file=sys.stderr)
        if os.environ.get("GITHUB_ACTIONS") == "true":
            message = str(error).replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
            print(f"::error::{message}")
        sys.exit(1)
