#!/usr/bin/env bash
# SPDX-License-Identifier: ISC
# Golden-hash parity for the UEFI build: boots QEMU/OVMF once with W4.efi as
# \EFI\BOOT\BOOTX64.EFI; \w4native\options.txt makes it run every cart of
# tests/golden/hashes.txt as a -headless batch and power off; then the
# results are compared with the golden file.
#
#   tests/run-uefi.sh [W4.efi]        (default build/uefi/W4.efi: make uefi)
#   SMP=4 tests/run-uefi.sh           more CPUs (default 1)
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EFI=$(realpath "${1:-$ROOT/build/uefi/W4.efi}")
GOLDEN="$ROOT/tests/golden/hashes.txt"
ESP="$ROOT/build/uefi/qemu/test-esp"

rm -rf "$ESP"; mkdir -p "$ESP/EFI/BOOT" "$ESP/carts" "$ESP/input" "$ESP/w4native"
cp "$EFI" "$ESP/EFI/BOOT/BOOTX64.EFI"
printf '# tests/run-uefi.sh\r\n-batch vol0:\\w4native\\batch.txt -poweroff\r\n' > "$ESP/w4native/options.txt"
while read -r cart frames _; do
  cp "$ROOT/tests/carts/$cart.wasm" "$ESP/carts/"
  input=""
  if [[ -f $ROOT/tests/input/$cart.txt ]]; then
    cp "$ROOT/tests/input/$cart.txt" "$ESP/input/"
    input="-input input\\$cart.txt"
  fi
  if [[ -f $ROOT/tests/input/$cart.rom ]]; then
    cp "$ROOT/tests/input/$cart.rom" "$ESP/input/"
    input="$input -rom input\\$cart.rom"
  fi
  printf -- '-headless carts\\%s.wasm -frames %s %s -out results.txt\r\n' "$cart" "$frames" "$input"
done < "$GOLDEN" > "$ESP/w4native/batch.txt"

echo "running $(wc -l < "$GOLDEN") carts in QEMU..."
LOG="$ROOT/build/uefi/qemu/test-console.log"
# Some KVM hosts hang OVMF intermittently in early boot (seen with QEMU 11.1 on
# Linux 7.3): retry when the boot manager has not spoken after 20 s.
# NOKVM=1 uses TCG instead (slower, but boots reliably).
for attempt in 1 2 3 4 5; do
  rm -f "$ESP/results.txt"
  setsid timeout "${TIMEOUT:-600}" "$ROOT/scripts/run-uefi.sh" -s "${SMP:-1}" -e "$ESP" < /dev/null > "$LOG" 2>&1 &
  pid=$!
  booted=0
  for _ in $(seq 40); do
    sleep 0.5
    if grep -q BdsDxe "$LOG"; then booted=1; break; fi
    kill -0 $pid 2>/dev/null || break
  done
  if [[ $booted -eq 1 ]]; then wait $pid || true; break; fi
  echo "  boot stalled (attempt $attempt), retrying" >&2
  kill -TERM -- -$pid 2>/dev/null || true; wait $pid 2>/dev/null || true   # whole session: QEMU too
done

fail=0
while read -r cart frames expected; do
  got=$(grep "^$cart $frames " "$ESP/results.txt" 2>/dev/null | head -1 | cut -d' ' -f3- | tr -d '\r' || true)
  if [[ $got == "$expected" ]]; then
    echo "ok    $cart"
  else
    echo "FAIL  $cart"; echo "  expected $expected"; echo "  got      ${got:-(nothing; see build/uefi/qemu/test-console.log and build/uefi/qemu/test-esp/w4native/w4native.log)}"; fail=1
  fi
done < "$GOLDEN"
exit $fail
