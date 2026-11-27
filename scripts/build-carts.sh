#!/usr/bin/env bash
# Build the C example carts of upstream WASM-4 into tests/carts/ with the
# system clang (wasm32 target + wasm-ld). The examples need no libc.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
EX=$ROOT/third_party/wasm4/examples
OUT=$ROOT/tests/carts
mkdir -p "$OUT"
for e in watris platformer-test sound-demo multiplayer; do
  clang --target=wasm32 -nostdlib -Oz -flto -fno-exceptions -Wno-unused \
    -Wl,-zstack-size=1024,--no-entry,--import-memory \
    -Wl,--initial-memory=65536,--max-memory=65536,--global-base=6560 \
    -Wl,--strip-all,--gc-sections,--allow-undefined \
    -Wl,--export=start,--export=update \
    -o "$OUT/$e.wasm" "$EX/$e"/src/*.c
  echo "built $OUT/$e.wasm ($(stat -c %s "$OUT/$e.wasm") bytes)"
done
