#!/usr/bin/env bash
# SPDX-License-Identifier: ISC
# Build the C example carts of upstream WASM-4 (sources vendored in
# tests/carts/src, ISC) into tests/carts/ with the
# system clang (wasm32 target + wasm-ld). The examples need no libc.
# --no-stack-first: newer wasm-ld puts the C stack at address 0 by default,
# which overlaps the WASM-4 registers and framebuffer (0x00-0x19a0).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
EX=$ROOT/tests/carts/src
OUT=$ROOT/tests/carts
mkdir -p "$OUT"
for e in watris platformer-test sound-demo multiplayer; do
  clang --target=wasm32 -nostdlib -Oz -flto -fno-exceptions -Wno-unused \
    -Wl,-zstack-size=1024,--no-stack-first,--no-entry,--import-memory \
    -Wl,--initial-memory=65536,--max-memory=65536,--global-base=6560 \
    -Wl,--strip-all,--gc-sections,--allow-undefined \
    -Wl,--export=start,--export=update \
    -o "$OUT/$e.wasm" "$EX/$e"/*.c
  echo "built $OUT/$e.wasm ($(stat -c %s "$OUT/$e.wasm") bytes)"
done
