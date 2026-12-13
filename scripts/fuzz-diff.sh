#!/usr/bin/env bash
# SPDX-License-Identifier: ISC
# Differential fuzzing of the vendored wasm3 against V8 (development only).
#
#   scripts/fuzz-diff.sh RUNNER [FIRST_SEED] [COUNT]
#
#   RUNNER  build/<arch>/spec-runner (make spec-runner, or make spec-test once)
#
# For each seed, `wasm-tools smith` generates a valid WebAssembly 2.0 module
# without SIMD (reference types, bulk memory and multi-value on; NaNs
# canonicalized; every loop bounded). Its exported functions are called in
# order with fixed arguments by `RUNNER --invoke-all` and by
# tests/spec/fuzz-v8.mjs under Node; the results, traps, exported globals and
# memory must match. Mismatching modules are kept in build/fuzz/.
# "exhaustion" (stack overflow) is not compared: the engines' limits differ.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
RUNNER=$(realpath "$1"); FIRST=${2:-1}; COUNT=${3:-500}
OUT="$ROOT/build/fuzz"; mkdir -p "$OUT"
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT

SMITH=(wasm-tools smith --ensure-termination --canonicalize-nans true --export-everything true
  --simd-enabled false --relaxed-simd-enabled false --threads-enabled false --tail-call-enabled false
  --gc-enabled false --exceptions-enabled false --memory64-enabled false --extended-const-enabled false
  --custom-page-sizes-enabled false --wide-arithmetic-enabled false --compact-imports-enabled false
  --reference-types-enabled true --bulk-memory-enabled true --multi-value-enabled true
  --max-imports 0 --max-memories 1 --min-funcs 4 --max-funcs 40 --min-exports 4)

same=0; differ=0; skipped=0
for ((seed = FIRST; seed < FIRST + COUNT; seed++)); do
  python3 -I -c "import random,sys; random.seed($seed); sys.stdout.buffer.write(random.randbytes(16384))" > "$TMP/seed"
  if ! "${SMITH[@]}" "$TMP/seed" -o "$TMP/m.wasm" 2>/dev/null; then skipped=$((skipped + 1)); continue; fi
  "$RUNNER" --invoke-all "$TMP/m.wasm" 2>&1 | grep -v ': exhaustion$' > "$TMP/wasm3.txt" || true
  node "$ROOT/tests/spec/fuzz-v8.mjs" "$TMP/m.wasm" 2>&1 | grep -v ': exhaustion$' > "$TMP/v8.txt" || true
  if cmp -s "$TMP/wasm3.txt" "$TMP/v8.txt"; then
    same=$((same + 1))
  else
    differ=$((differ + 1))
    cp "$TMP/m.wasm" "$OUT/seed-$seed.wasm"
    diff "$TMP/v8.txt" "$TMP/wasm3.txt" > "$OUT/seed-$seed.diff" || true
    echo "seed $seed: different (build/fuzz/seed-$seed.wasm, .diff: < V8, > wasm3)"
  fi
done
echo "seeds $FIRST..$((FIRST + COUNT - 1)): $same same, $differ different, $skipped not generated"
[[ $differ -eq 0 ]]
