#!/usr/bin/env bash
# SPDX-License-Identifier: ISC
# Prepare the files for a bootable USB stick (or any FAT32 EFI partition) in a
# folder. Nothing is written to any device: copy the folder's contents to the
# root of a FAT32-formatted stick yourself.
#
#   scripts/make-stick.sh DIR [--shell] [CART.wasm|CARTS_DIR ...]
#
#   DIR       output folder (created; existing files with the same names are replaced)
#   --shell   boot the UEFI Shell, which runs W4.efi from startup.nsh (5 s to
#             interrupt; handy for -info and other options). Default: W4.efi
#             itself is \EFI\BOOT\BOOTX64.EFI.
#   carts     copied to \carts\ (default: tests/carts)
#
# Uses the RELEASE build (scripts/build-uefi.sh -b RELEASE) if present, else DEBUG.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -ge 1 ]] || { sed -n '3,15p' "$0"; exit 1; }
OUT=$1; shift
SHELL_BOOT=0
CARTS=()
for a in "$@"; do
  if [[ $a == --shell ]]; then SHELL_BOOT=1; else CARTS+=("$a"); fi
done
[[ ${#CARTS[@]} -gt 0 ]] || CARTS=("$ROOT/tests/carts")

EFI="$ROOT/build-uefi/Build/W4Pkg/RELEASE_GCC/X64/W4.efi"
[[ -f $EFI ]] || EFI="$ROOT/build-uefi/Build/W4Pkg/DEBUG_GCC/X64/W4.efi"
[[ -f $EFI ]] || { echo "no W4.efi: run scripts/build-uefi.sh -b RELEASE" >&2; exit 1; }
SHELL_EFI="$ROOT/build-uefi/Build/Shell/RELEASE_GCC/X64/ShellPkg/Application/Shell/Shell/OUTPUT/Shell.efi"

mkdir -p "$OUT/EFI/BOOT" "$OUT/carts" "$OUT/w4native/palettes"
if [[ $SHELL_BOOT -eq 1 ]]; then
  [[ -f $SHELL_EFI ]] || { echo "no Shell.efi: run scripts/build-uefi.sh shell" >&2; exit 1; }
  cp "$SHELL_EFI" "$OUT/EFI/BOOT/BOOTX64.EFI"
  cp "$EFI" "$OUT/W4.efi"
  printf '@echo -off\r\nfor %%i run (0 9)\r\n  if exist fs%%i:\\W4.efi then\r\n    fs%%i:\r\n    W4.efi\r\n    exit\r\n  endif\r\nendfor\r\n' > "$OUT/startup.nsh"
else
  cp "$EFI" "$OUT/EFI/BOOT/BOOTX64.EFI"
fi
for c in "${CARTS[@]}"; do
  if [[ -d $c ]]; then cp "$c"/*.wasm "$OUT/carts/"; else cp "$c" "$OUT/carts/"; fi
done
cp "$ROOT"/palettes/*.hex "$ROOT/palettes/CREDITS.md" "$OUT/w4native/palettes/"
cp "$ROOT/LICENSE" "$ROOT/THIRD_PARTY_NOTICES.md" "$OUT/w4native/"
echo "prepared $OUT ($(du -sh "$OUT" | cut -f1)): copy its contents to the root of a FAT32 stick"
