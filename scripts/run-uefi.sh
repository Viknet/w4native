#!/usr/bin/env bash
# SPDX-License-Identifier: ISC
# Run W4.efi in QEMU + OVMF.
#
#   scripts/run-uefi.sh [-g] [-u] [-a] [-s N] [W4.efi] [W4.efi arguments...]
#   scripts/run-uefi.sh -e DIR        boot DIR as the ESP as is (tests: own startup.nsh)
#
#   -g   graphical window (GTK); default -nographic (console on this terminal, Ctrl-A X quits)
#   -u   xHCI with USB keyboard, mouse and tablet
#   -a   direct boot: W4.efi as \EFI\BOOT\BOOTX64.EFI (arguments go to \w4native\options.txt)
#   -s N SMP: N CPUs (default 1; on some KVM hosts OVMF intermittently hangs
#        during early boot with more)
#
# The ESP folder build/uefi/qemu/esp (rebuilt each run) holds W4.efi, tests/carts
# as \carts and palettes as \w4native\palettes. It is packed into a FAT image
# with mtools (QEMU's writable fat: folders crash when the guest creates
# directories) and everything is copied back to the folder when QEMU exits, so
# logs and saves written by W4.efi show up there. Without -a the launcher
# (make uefi) boots as \EFI\BOOT\BOOTX64.EFI; W4.efi arguments are written to
# \w4native\options.txt (used when W4.efi starts without arguments).
# Env: OVMF_CODE / OVMF_VARS override the firmware paths, QEMU_EXTRA adds options.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="$ROOT/build/uefi/qemu"
EFI="$ROOT/build/uefi/W4.efi"
LAUNCHER="$ROOT/build/uefi/Launcher.efi"

GRAPHIC=0; USB=0; DIRECT=0; SMP=1; ESPDIR=""
while getopts "guas:e:" opt; do
  case $opt in
    g) GRAPHIC=1 ;; u) USB=1 ;; a) DIRECT=1 ;; s) SMP=$OPTARG ;; e) ESPDIR=$OPTARG ;;
    *) sed -n '3,18p' "$0"; exit 1 ;;
  esac
done
shift $((OPTIND-1))
if [[ $# -gt 0 && ${1,,} == *.efi ]]; then EFI=$(realpath "$1"); shift; fi
[[ ${1:-} == -- ]] && shift

# OVMF: Arch, Debian/Ubuntu, Fedora layouts.
for c in /usr/share/edk2/x64/OVMF_CODE.4m.fd /usr/share/OVMF/OVMF_CODE_4M.fd /usr/share/edk2/ovmf/OVMF_CODE.fd /usr/share/OVMF/OVMF_CODE.fd; do
  [[ -z ${OVMF_CODE:-} && -f $c ]] && OVMF_CODE=$c
done
for v in /usr/share/edk2/x64/OVMF_VARS.4m.fd /usr/share/OVMF/OVMF_VARS_4M.fd /usr/share/edk2/ovmf/OVMF_VARS.fd /usr/share/OVMF/OVMF_VARS.fd; do
  [[ -z ${OVMF_VARS:-} && -f $v ]] && OVMF_VARS=$v
done
[[ -n ${OVMF_CODE:-} && -n ${OVMF_VARS:-} ]] || { echo "OVMF not found; set OVMF_CODE and OVMF_VARS" >&2; exit 1; }

mkdir -p "$WORK"
if [[ -n $ESPDIR ]]; then
  ESP=$(realpath "$ESPDIR")
else
  ESP="$WORK/esp"
  rm -rf "$ESP"; mkdir -p "$ESP/EFI/BOOT" "$ESP/carts" "$ESP/w4native"
  cp "$EFI" "$ESP/W4.efi"
  cp "$ROOT"/tests/carts/*.wasm "$ESP/carts/"
  cp -R "$ROOT/palettes" "$ESP/w4native/palettes"
  if [[ $DIRECT -eq 1 ]]; then
    cp "$EFI" "$ESP/EFI/BOOT/BOOTX64.EFI"
  else
    [[ -f $LAUNCHER ]] || { echo "missing $LAUNCHER: run make uefi" >&2; exit 1; }
    cp "$LAUNCHER" "$ESP/EFI/BOOT/BOOTX64.EFI"
  fi
  [[ $# -gt 0 ]] && printf '%s\r\n' "$*" > "$ESP/w4native/options.txt"
fi

cp "$OVMF_VARS" "$WORK/OVMF_VARS.fd"          # fresh NVRAM every run
# shellcheck disable=SC2054  # commas separate QEMU sub-options
ARGS=(
  -machine q35 -m 512M -smp "$SMP"
  -drive if=pflash,format=raw,readonly=on,file="$OVMF_CODE"
  -drive if=pflash,format=raw,file="$WORK/OVMF_VARS.fd"
  -drive format=raw,file="$WORK/esp.img"
  -nic none
)
[[ -z ${NOKVM:-} && -r /dev/kvm && -w /dev/kvm ]] && ARGS+=(-enable-kvm -cpu host)
if [[ $GRAPHIC -eq 1 ]]; then ARGS+=(-serial stdio); else ARGS+=(-nographic); fi
# shellcheck disable=SC2054
[[ $USB -eq 1 ]] && ARGS+=(-device qemu-xhci,id=xhci -device usb-kbd -device usb-mouse -device usb-tablet)
# shellcheck disable=SC2206
[[ -n ${QEMU_EXTRA:-} ]] && ARGS+=($QEMU_EXTRA)
command -v mcopy >/dev/null || { echo "needs mtools (mformat, mcopy)" >&2; exit 1; }
# 64 MiB disk: MBR with one EFI system partition (FAT32) from 1 MiB.
IMG="$WORK/esp.img"; PART="$IMG@@1M"
rm -f "$IMG"; truncate -s 64M "$IMG"
printf 'label: dos\nstart=2048, type=ef\n' | sfdisk -q "$IMG"
mformat -i "$PART" -T 129024 -h 64 -s 32 -F -v W4ESP ::
mcopy -i "$PART" -s -Q "$ESP"/* ::/
rc=0
qemu-system-x86_64 "${ARGS[@]}" || rc=$?
mcopy -i "$PART" -s -n -o -Q ::/* "$ESP"/ 2>/dev/null || true
exit $rc
