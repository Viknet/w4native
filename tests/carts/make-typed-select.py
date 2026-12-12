#!/usr/bin/env python3
# SPDX-License-Identifier: ISC
# Writes typed-select.wasm: a regression cart for typed `select` (opcode 0x1c,
# `select t`), which wasm3 couldn't compile before src/wasm3/m3_compile.c
# learned it (see src/wasm3/README.md). Compilers such as franca emit it; the
# mandelbrot cart on wasm4.org showed nothing because update() never compiled.
# update() counts frames and, with the frame's lowest bit as the condition,
# stores one typed select per value type (i32, i64, f32, f64) into the
# framebuffer, so the video hash checks every result. Without the fix the
# player reports "no operation found for opcode (1c)".
import struct
import sys

def leb(n):
    out = bytearray()
    while True:
        b = n & 0x7f; n >>= 7
        if n: out.append(b | 0x80)
        else: out.append(b); return bytes(out)

def sec(i, d): return bytes([i]) + leb(len(d)) + d
def name(x): return leb(len(x)) + x
def i32(v): return b'\x41' + leb(v)            # small non-negative constants only
def sel(t): return b'\x1c\x01' + bytes([t])     # select (result t)

COUNTER = 0x19a0
types = leb(1) + b'\x60\x00\x00'
imports = leb(1) + name(b'env') + name(b'memory') + b'\x02\x00\x01'
funcs = leb(1) + leb(0)
exports = leb(1) + name(b'update') + b'\x00' + leb(0)
update = (
    i32(COUNTER) + i32(COUNTER) + b'\x28\x02\x00' + i32(1) + b'\x6a' + b'\x22\x00'   # c = ++counter
    + b'\x36\x02\x00'
    + b'\x20\x00' + i32(1) + b'\x71' + b'\x21\x01'                                    # cond = c & 1
    # framebuffer + 0: i32 select(c * 3, c * 5, cond)
    + i32(0xa0) + b'\x20\x00' + i32(3) + b'\x6c' + b'\x20\x00' + i32(5) + b'\x6c' + b'\x20\x01' + sel(0x7f)
    + b'\x36\x02\x00'
    # framebuffer + 8: i64 select(c * 7, c * 11, cond)
    + i32(0xa8) + b'\x20\x00\xad\x42\x07\x7e' + b'\x20\x00\xad\x42\x0b\x7e' + b'\x20\x01' + sel(0x7e)
    + b'\x37\x03\x00'
    # framebuffer + 16: f32 select(c * 1.5, c * 2.5, cond)
    + i32(0xb0) + b'\x20\x00\xb3\x43' + struct.pack('<f', 1.5) + b'\x94'
    + b'\x20\x00\xb3\x43' + struct.pack('<f', 2.5) + b'\x94' + b'\x20\x01' + sel(0x7d)
    + b'\x38\x02\x00'
    # framebuffer + 24: f64 select(c * 0.25, c * 0.75, cond)
    + i32(0xb8) + b'\x20\x00\xb8\x44' + struct.pack('<d', 0.25) + b'\xa2'
    + b'\x20\x00\xb8\x44' + struct.pack('<d', 0.75) + b'\xa2' + b'\x20\x01' + sel(0x7c)
    + b'\x39\x03\x00'
    + b'\x0b')
code = leb(1) + name(leb(1) + b'\x02\x7f' + update)
sys.stdout.buffer.write(b'\x00asm\x01\x00\x00\x00' + sec(1, types) + sec(2, imports)
                        + sec(3, funcs) + sec(7, exports) + sec(10, code))
