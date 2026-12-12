#!/usr/bin/env bash
# SPDX-License-Identifier: ISC
# Prepare the files for a bootable USB stick (or any FAT32 EFI partition) in a
# folder. Nothing is written to any device: copy the folder's contents to the
# root of a FAT32-formatted stick yourself.
#
#   scripts/make-stick.sh DIR [--direct] [CART.wasm|CARTS_DIR ...]
#
#   DIR       output folder (created; existing files with the same names are replaced)
#   --direct  W4.efi itself is \EFI\BOOT\BOOTX64.EFI (straight to the cart list).
#             Default: the launcher boots, with W4.efi in the root.
#   carts     copied to \carts\ (default: tests/carts)
#
# Needs make uefi first.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -ge 1 ]] || { sed -n '3,14p' "$0"; exit 1; }
OUT=$1; shift
DIRECT=0
CARTS=()
for a in "$@"; do
  if [[ $a == --direct ]]; then DIRECT=1; else CARTS+=("$a"); fi
done
[[ ${#CARTS[@]} -gt 0 ]] || CARTS=("$ROOT/tests/carts")

EFI="$ROOT/build/uefi/W4.efi"
LAUNCHER="$ROOT/build/uefi/Launcher.efi"
[[ -f $EFI && -f $LAUNCHER ]] || { echo "no W4.efi or Launcher.efi: run make uefi" >&2; exit 1; }

mkdir -p "$OUT/EFI/BOOT" "$OUT/carts" "$OUT/w4native/palettes"
if [[ $DIRECT -eq 1 ]]; then
  cp "$EFI" "$OUT/EFI/BOOT/BOOTX64.EFI"
else
  cp "$LAUNCHER" "$OUT/EFI/BOOT/BOOTX64.EFI"
  cp "$EFI" "$OUT/W4.efi"
fi
for c in "${CARTS[@]}"; do
  if [[ -d $c ]]; then cp "$c"/*.wasm "$OUT/carts/"; else cp "$c" "$OUT/carts/"; fi
done
cp "$ROOT"/palettes/*.hex "$ROOT/palettes/CREDITS.md" "$OUT/w4native/palettes/"
cp "$ROOT/LICENSE" "$ROOT/THIRD_PARTY_NOTICES.md" "$OUT/w4native/"
echo "prepared $OUT ($(du -sh "$OUT" | cut -f1)): copy its contents to the root of a FAT32 stick"
