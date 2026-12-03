#!/usr/bin/env bash
# GemOS smoke test: build the image and boot it in headless QEMU.
#
# Usage:  tools/smoke.sh [--no-build]
#                        [--stress [CYCLES] | --matrix | --selftest | --editor |
#                         --explorer | --packages | --install | --install-cd]
#
#   --stress   load test instead of the smoke test: CYCLES (default 25)
#              rounds of opening, typing into and closing all programs
#   --matrix   the smoke test on every machine variant: 32/64/256 MB,
#              no GemFS partition, 4 MB VRAM (smaller mode, no page flip),
#              a partition without GemFS or with a damaged superblock
#              (the disk must stay unchanged), a
#              second boot of the same disk (must write nothing), a
#              disk that writes slowly, a machine without ACPI
#              (Shutdown halts instead of turning it off), and a disk
#              after a crash (blocks and inodes that nothing uses: the
#              kernel frees them at mount, unless it cannot read the
#              whole tree), and disks with room after GemFS (it grows
#              into it at mount, and again on a disk made bigger still)
#   --editor   the text editor with files: type, Esc and the close button
#              ask about unsaved text, save as, reopen from the File
#              Explorer, save again, discard, and a refused save over a
#              program; the saved file is checked on the host
#   --explorer start in Home, create and rename entries with the context
#              menu, then reboot and double-click the renamed document
#   --install  start from the install floppy, install GemOS on an empty
#              disk with GemOS Setup, restart and start from the disk
#   --install-cd the same from the install CD (build/gemos.iso) on a PC
#              like the Toshiba Satellite 2060CDS: a Pentium-class CPU,
#              160 MB, 2 MB of VRAM (800x600); the CD drive opens after the
#              install, and Version Manager reads the CD on the next start
#   --packages Version Manager with a USB stick, a CD and a FAT12 floppy:
#              install a new kernel from the stick and an app from the CD,
#              refuse a damaged package on the floppy, start the app from
#              the Apps menu, then restart into the new kernel
#   --selftest build and boot the self-test image (make selftest):
#              heap, pool, ELF loader, GemFS and the file syscalls, FPU
#              state, every exception from Ring 3, and a kernel stack
#              overflow that must end in the double fault handler; boots
#              twice so the second boot checks the files of the first
#
# Environment:
#   QEMU           emulator binary (default: qemu-system-i386)
#   SMOKE_TIMEOUT  hard limit for the QEMU part in seconds
#                  (default: 600, with --stress 1800, with --matrix 3600)
#   SMOKE_OUT      artifacts directory (default: build/smoke, build/stress,
#                  build/matrix, build/selftest-run, build/editor, build/explorer,
#                  build/packages, build/install, build/install-cd)
#
# The QEMU part lives in tools/smoke.py (Python 3, standard library only).
# Prints one PASS/FAIL line per check and ends with "SMOKE: PASS" or
# "SMOKE: FAIL"; the exit status is 0 only on PASS.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build=1
stress=0
matrix=0
selftest=0
editor=0
explorer=0
packages=0
install=0
install_cd=0

while [ $# -gt 0 ]; do
  case "$1" in
    --no-build) build=0 ;;
    --stress)
      stress=25
      if [ $# -gt 1 ] && [[ "$2" =~ ^[0-9]+$ ]]; then stress="$2"; shift; fi
      ;;
    --matrix) matrix=1 ;;
    --selftest) selftest=1 ;;
    --editor) editor=1 ;;
    --explorer) explorer=1 ;;
    --packages) packages=1 ;;
    --install) install=1 ;;
    --install-cd) install_cd=1 ;;
    -h|--help) awk 'NR == 1 { next } /^#/ { print; next } { exit }' "$0"
               exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
  shift
done

image="$root/build/gemos.img"
target=all
if [ "$selftest" -eq 1 ]; then
  out="${SMOKE_OUT:-$root/build/selftest-run}"
  limit="${SMOKE_TIMEOUT:-600}"
  image="$root/build/selftest/gemos.img"
  target=selftest
elif [ "$matrix" -eq 1 ]; then
  out="${SMOKE_OUT:-$root/build/matrix}"
  limit="${SMOKE_TIMEOUT:-3600}"
elif [ "$editor" -eq 1 ]; then
  out="${SMOKE_OUT:-$root/build/editor}"
  limit="${SMOKE_TIMEOUT:-600}"
elif [ "$explorer" -eq 1 ]; then
  out="${SMOKE_OUT:-$root/build/explorer}"
  limit="${SMOKE_TIMEOUT:-600}"
elif [ "$install_cd" -eq 1 ]; then
  out="${SMOKE_OUT:-$root/build/install-cd}"
  limit="${SMOKE_TIMEOUT:-600}"
  image="$root/build/gemos.iso"
elif [ "$install" -eq 1 ]; then
  out="${SMOKE_OUT:-$root/build/install}"
  limit="${SMOKE_TIMEOUT:-600}"
  image="$root/build/install.img"
elif [ "$packages" -eq 1 ]; then
  out="${SMOKE_OUT:-$root/build/packages}"
  limit="${SMOKE_TIMEOUT:-600}"
elif [ "$stress" -gt 0 ]; then
  out="${SMOKE_OUT:-$root/build/stress}"
  limit="${SMOKE_TIMEOUT:-1800}"
else
  out="${SMOKE_OUT:-$root/build/smoke}"
  limit="${SMOKE_TIMEOUT:-600}"
fi

if [ "$build" -eq 1 ]; then
  echo "== make $target"
  if ! make -C "$root" "$target"; then
    echo "SMOKE: FAIL (build)"
    exit 1
  fi
fi

echo "== QEMU smoke test (limit ${limit}s, artifacts in ${out})"
# leave the Python driver some slack to stop QEMU and print its report
budget=$(( limit > 60 ? limit - 30 : limit ))
cmd=(python3 "$root/tools/smoke.py" --image "$image"
     --out "$out" --timeout "$budget" --stress "$stress")
if [ "$matrix" -eq 1 ]; then
  cmd+=(--matrix)
fi
if [ "$selftest" -eq 1 ]; then
  cmd+=(--selftest)
fi
if [ "$editor" -eq 1 ]; then
  cmd+=(--editor)
fi
if [ "$explorer" -eq 1 ]; then
  cmd+=(--explorer)
fi
if [ "$packages" -eq 1 ]; then
  cmd+=(--packages)
fi
if [ "$install" -eq 1 ]; then
  cmd+=(--install)
fi
if [ "$install_cd" -eq 1 ]; then
  # the Toshiba Satellite 2060CDS: K6-2 (no CMOV, no FXSR), 2 MB of VRAM
  cmd+=(--install --boot cdrom --cpu pentium --memory 160 --vga-mem 2
        --resolution 800x600)
fi
status=0
if command -v timeout >/dev/null 2>&1; then
  timeout --kill-after=15 "$limit" "${cmd[@]}" || status=$?
else
  "${cmd[@]}" || status=$?
fi

case "$status" in
  0) ;;
  124|137) echo "SMOKE: FAIL (hard timeout after ${limit}s)"; status=1 ;;
esac
exit "$status"
