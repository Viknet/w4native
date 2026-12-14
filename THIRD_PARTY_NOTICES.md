# Third-party notices

w4native's own code is under the ISC licence (see [LICENSE](LICENSE)). It is
built from, and its binaries contain, the third-party components below.
Each is under its own licence, reproduced in full here. Every one of them
allows redistribution in source and binary form, including commercial use.
Most require that their copyright notice and licence text accompany the
software, which is what this file is for: **ship it with every binary.**

| Component | Version | Licence | Where | In which binaries |
|---|---|---|---|---|
| [WASM-4](https://github.com/aduros/wasm4) runtime core | `a79314d` | ISC | `src/core` (vendored, with changes), test cart sources in `tests/carts/src` | all |
| [wasm3](https://github.com/wasm3/wasm3) interpreter | `d77cd81` (as pinned by WASM-4) | MIT | `src/wasm3` (vendored, extended to WebAssembly 2.0) | all |
| [musl](https://musl.libc.org) math functions | 1.2.5 | MIT | `src/libc/musl` | Linux binaries, `W4.efi` |
| Test carts | built from WASM-4 `examples/` | ISC | `tests/carts/*.wasm` | none (test data) |
| Colour palettes | from Lospec | no licence stated, credited | `palettes/` | data shipped with the players |

Everything else is w4native's own code under its ISC licence, including the
C library in `src/libc` (apart from `src/libc/musl`), the Wayland, X11,
PulseAudio, ALSA and evdev clients in `src/linux`, the UEFI definitions in
`uefi/include` (written from the UEFI specification) and the UEFI runtime in
`uefi/rt`. The macOS app links only the system's libSystem and frameworks.

---

## 1. WASM-4 (ISC)

Vendored in `src/core`: `runtimes/native/src/{runtime,apu,
framebuffer,util}.c`, their headers and `src/backend/wasm_wasm3.c`. Changes,
marked `w4native`: `wasm_wasm3.c` stops a cart with the reason when its
`start` or `update` can't be compiled, instead of ignoring the error; fatal
errors (`wasm_wasm3.c` `check`, `runtime.c` `panic`) go to an optional
`w4_fatalHandler` before exiting, so the desktop player can show them and
return to its cart browser; and a cart may have more than 64 KiB of memory
(`w4_wasmInitPages`, `w4_runtimeSetMemorySize`: bounds checks and savestates
cover all of it) and be handed a file (`w4_wasmLoadRom`).

Parts of w4native were adapted from WASM-4's native backends: the cart
footer format and loader (`src/common/bundle.c`, `src/common/cart.c`), the
2bpp-to-RGB composite loop and the keyboard map (`src/common/player.c`). The test carts in
`tests/carts/` are compiled, without modification, from WASM-4's `examples/`
(sources vendored in `tests/carts/src`)
(watris, platformer-test, sound-demo, multiplayer).

```
Copyright (c) Bruno Garcia

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH
REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM
LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR
OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
PERFORMANCE OF THIS SOFTWARE.
```

"WASM-4" is the name of the original project. w4native is an independent
player for its carts and is not affiliated with or endorsed by it.

## 2. wasm3 (MIT)

Vendored in `src/wasm3` (the interpreter from `source/`; the `m3_api_*` host
APIs are left out) and modified by w4native: it was extended to
WebAssembly 2.0 without SIMD (module instances, tables, reference types,
bulk memory and table instructions, a strict validator in the new file
`m3_validate.c`), with some fixes and a stop flag for hung carts. The
changes are marked `w4native` in the source and listed in
`src/wasm3/README.md`; they are under w4native's ISC licence, the rest
under wasm3's MIT licence below.

Individual source files name Steven Massey and Volodymyr Shymanskyy.

```
MIT License

Copyright (c) 2019 Steven Massey, Volodymyr Shymanskyy

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## 3. musl (MIT) — `src/libc/musl/`

These files are unmodified from musl 1.2.5: `ceil`, `ceilf`, `floor`,
`floorf`, `trunc`, `truncf`, `rint`, `rintf`, `powf` with its data tables,
and the `__math_*f` error helpers. They come with the internal headers
`libm.h`, `fp_arch.h`, `powf_data.h` and `exp2f_data.h`. `libm.h` has one
added line, an include of the `hidden` visibility macro. The full musl
copyright file is in `src/libc/musl/COPYRIGHT`. They are part of the Linux
binaries and `W4.efi`; the macOS app uses the system's math library instead.

```
Copyright © 2005-2020 Rich Felker, et al.

Permission is hereby granted, free of charge, to any person obtaining
a copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to
the following conditions:

The above copyright notice and this permission notice shall be
included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

`powf` and its tables are by Szabolcs Nagy, originally from ARM's
optimized-routines; the same code is in glibc and in macOS's libm, which is
why every build reproduces the same audio hashes.

## 4. Colour palettes (`palettes/`)

The 140 four-colour `.hex` palettes come, unmodified, from the
[Lospec Palette List](https://lospec.com/palette-list/). Lospec states no
licence for them. Each palette is credited to its author, with a link, in
[palettes/CREDITS.md](palettes/CREDITS.md), which is installed alongside the
palettes.

## 5. Not included

- Build and test tools: the C compiler and linker, make, clang/wasm-ld for `scripts/build-carts.sh`, QEMU and OVMF for `tests/run-uefi.sh`. Using them adds no code from them to w4native beyond the compiler's own helper library (libgcc or compiler-rt builtins), which their licences' runtime exceptions cover.
- The operating system's services the players talk to at run time (the Linux kernel, a Wayland compositor or X server, PipeWire/PulseAudio, the UEFI firmware, macOS's libSystem and frameworks). None of their code is shipped with w4native.
