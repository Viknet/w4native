#!/usr/bin/env python3
# SPDX-License-Identifier: ISC
# Writes loop-params.wasm: a regression cart for a wasm3 bug (fixed by
# src/wasm3/m3_compile.c, see src/wasm3/README.md) where `br` from inside a nested block back to a loop
# that takes parameters restarted the loop with its old parameters, so it never
# ended. start() runs such a loop (i = 0; loop (param i32) ... br 1 with i+1
# until i == 10) and writes the iteration count, 11, into the framebuffer.
# Without the fix the cart hangs at start.
import sys

def leb(n):
    out = bytearray()
    while True:
        b = n & 0x7f; n >>= 7
        if n: out.append(b | 0x80)
        else: out.append(b); return bytes(out)

def sec(i, d): return bytes([i]) + leb(len(d)) + d
def name(x): return leb(len(x)) + x

types = leb(2) + b'\x60\x00\x00' + b'\x60\x01\x7f\x00'           # 0: () -> (), 1: (i32) -> () block type
imports = leb(1) + name(b'env') + name(b'memory') + b'\x02\x00\x01'
funcs = leb(2) + leb(0) + leb(0)
exports = leb(2) + name(b'start') + b'\x00' + leb(0) + name(b'update') + b'\x00' + leb(1)
start = (b'\x41\x00'                       # i32.const 0         (loop parameter)
         b'\x03\x01'                       # loop (param i32)
         b'\x21\x00'                       #   local.set i
         b'\x20\x01\x41\x01\x6a\x21\x01'   #   n = n + 1
         b'\x02\x40'                       #   block
         b'\x20\x00\x41\x0a\x4e\x0d\x00'   #     br_if 0 (i >= 10)
         b'\x20\x00\x41\x01\x6a\x0c\x01'   #     br 1 (the loop) with i + 1
         b'\x0b'                           #   end
         b'\x0b'                           # end
         b'\x41\xa0\x01\x20\x01\x3a\x00\x00'   # framebuffer[0] = n (11)
         b'\x0b')
code = leb(2) + name(leb(1) + b'\x02\x7f' + start) + name(b'\x00\x0b')
sys.stdout.buffer.write(b'\x00asm\x01\x00\x00\x00' + sec(1, types) + sec(2, imports)
                        + sec(3, funcs) + sec(7, exports) + sec(10, code))
