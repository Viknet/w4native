#!/usr/bin/env bash
# SPDX-License-Identifier: ISC
# Compare a runner's W4HASH lines against tests/golden/hashes.txt.
#
#   tests/run.sh <headless-runner>            check (exit 1 on any mismatch)
#   tests/run.sh <headless-runner> --update   regenerate the golden file
#
# Golden lines:  <cart> <frames> W4HASH frames=... video=... audio=... final=...
set -euo pipefail
RUNNER=$(realpath "$1")
cd "$(dirname "$0")"
GOLDEN=golden/hashes.txt
FRAMES=1500

run_one () {
  local cart=$1 args=(--frames "$FRAMES")
  [[ -f input/$cart.txt ]] && args+=(--input "input/$cart.txt")
  [[ -f input/$cart.rom ]] && args+=(--rom "input/$cart.rom")      # a file for carts that load one
  "$RUNNER" "carts/$cart.wasm" "${args[@]}" | grep '^W4HASH'
}

if [[ ${2:-} == --update ]]; then
  mkdir -p golden
  : > "$GOLDEN"
  for c in carts/*.wasm; do
    c=$(basename "$c" .wasm)
    echo "$c $FRAMES $(run_one "$c")" >> "$GOLDEN"
  done
  cat "$GOLDEN"
  exit 0
fi

fail=0
while read -r cart _frames expected; do
  got=$(run_one "$cart")
  if [[ $got == "$expected" ]]; then
    echo "ok    $cart"
  else
    echo "FAIL  $cart"; echo "  expected $expected"; echo "  got      $got"; fail=1
  fi
done < "$GOLDEN"
exit $fail
