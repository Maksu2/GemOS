#!/usr/bin/env python3
"""Package a tested GemOS system disk for QEMU and BIOS CD boot.

Every launcher carries the system disk (made once in the user's folder and
kept, with the files on it) and the update floppy (put in drive A at every
start: Version Manager installs a newer GemOS from it). The release also
gets the update floppy on its own, the install floppy (GemOS Setup puts
GemOS on an empty disk, docs/INSTALL.md), and an ISO that starts the
system disk through hard disk emulation (El Torito)."""

import argparse
import base64
import gzip
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile


TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
PACKAGES = {
    "Apple-Silicon": "RunGemOS.command",
    "Windows-x64": "RunGemOS.bat",
    "Linux": "RunGemOS.sh",
}


def payload(data):
    return base64.encodebytes(gzip.compress(data, mtime=0)).decode("ascii").rstrip()


def write_package(directory, platform, version, values):
    launcher = PACKAGES[platform]
    windows = platform == "Windows-x64"
    template = TOOLS / "release" / ("launch-gemos.bat.in" if windows else "launch-gemos.sh.in")
    content = template.read_text(encoding="utf-8")
    for key, value in values.items():
        content = content.replace("@" + key + "@", value)
    if windows:
        content = content.replace("\n", "\r\n")

    archive = directory / f"GemOS-{platform}-{version}.zip"
    entry = zipfile.ZipInfo(launcher)
    entry.create_system = 3
    entry.external_attr = 0o100755 << 16
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as zip_file:
        zip_file.writestr(entry, content, compress_type=zipfile.ZIP_DEFLATED)
    return archive


def package(image, floppy, install, output, version):
    image_bytes = image.read_bytes()
    if image_bytes[510:512] != b"\x55\xaa" or image_bytes[446 + 4] != 0x7F or \
            image_bytes[33 * 512 + 4:33 * 512 + 8] != b"GEMK":
        raise ValueError("expected a GemOS system disk (boot area and GemFS partition)")
    floppy_bytes = floppy.read_bytes()
    if len(floppy_bytes) != 1440 * 1024 or floppy_bytes[510:512] != b"\x55\xaa":
        raise ValueError("expected a 1.44 MiB FAT12 update floppy")
    install_bytes = install.read_bytes()
    if len(install_bytes) != 1440 * 1024 or install_bytes[33 * 512 + 4:33 * 512 + 8] != b"GEMK":
        raise ValueError("expected the 1.44 MiB install floppy")

    mit = (ROOT / "LICENSE").read_text(encoding="utf-8")
    ofl = (ROOT / "assets" / "OFL.txt").read_text(encoding="utf-8")
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".package-", dir=output) as temporary:
        directory = Path(temporary)
        values = {
            "VERSION": version,
            "LICENSES": "\n".join("# " + line for line in (mit + "\n" + ofl).splitlines()),
            "DISK64": payload(image_bytes),
            "FLOPPY64": payload(floppy_bytes),
            "DISK_SHA": hashlib.sha256(image_bytes).hexdigest(),
            "FLOPPY_SHA": hashlib.sha256(floppy_bytes).hexdigest(),
        }
        assets = [write_package(directory, platform, version, values) for platform in PACKAGES]
        update = directory / f"GemOS-{version}-update.img"
        shutil.copyfile(floppy, update)
        assets.append(update)
        setup = directory / f"GemOS-{version}-install.img"
        shutil.copyfile(install, setup)
        assets.append(setup)

        cdroot = directory / "cdroot"
        cdroot.mkdir()
        shutil.copyfile(image, cdroot / "gemos.img")
        (cdroot / "LICENSE.TXT").write_text(mit, encoding="utf-8")
        (cdroot / "OFL.TXT").write_text(ofl, encoding="utf-8")
        iso = directory / f"GemOS-{version}.iso"
        # hard disk emulation: the BIOS starts the system disk as drive 0x80
        subprocess.run(["genisoimage", "-quiet", "-V", "GEMOS", "-hard-disk-boot",
                        "-b", "gemos.img", "-c", "boot.cat", "-o", str(iso),
                        str(cdroot)], check=True)
        assets.append(iso)

        checksums = directory / "SHA256SUMS.txt"
        checksums.write_text("".join(
            f"{hashlib.sha256(asset.read_bytes()).hexdigest()}  {asset.name}\n"
            for asset in sorted(assets)), encoding="ascii")
        for asset in assets + [checksums]:
            destination = output / asset.name
            asset.replace(destination)
            print(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, default=ROOT / "build" / "gemos.img")
    parser.add_argument("--floppy", type=Path, default=ROOT / "build" / "update.img")
    parser.add_argument("--install", type=Path, default=ROOT / "build" / "install.img")
    parser.add_argument("--out", type=Path, default=ROOT / "build" / "release")
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", args.version):
        parser.error("version must be safe to use in a file name")
    package(args.image, args.floppy, args.install, args.out, args.version)


if __name__ == "__main__":
    main()
