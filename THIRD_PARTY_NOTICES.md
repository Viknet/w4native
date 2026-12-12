# Third-party notices

w4native's own code is under the ISC licence (see [LICENSE](LICENSE)). It is
built from, and its binaries contain, the third-party components below.
Each is under its own licence, reproduced in full here. Every one of them
allows redistribution in source and binary form, including commercial use.
Most require that their copyright notice and licence text accompany the
software, which is what this file is for: **ship it with every binary.**

| Component | Version | Licence | Where | In which binaries |
|---|---|---|---|---|
| [WASM-4](https://github.com/aduros/wasm4) runtime core | `a79314d` | ISC | `src/core` (vendored), test cart sources in `tests/carts/src` | all |
| [wasm3](https://github.com/wasm3/wasm3) interpreter | `d77cd81` (as pinned by WASM-4) | MIT | `src/wasm3` (vendored, two changes) | all |
| [SDL 3](https://libsdl.org) and the code bundled inside it (§3) | 3.4.20 | zlib, plus the licences in §3 | `third_party/SDL` (submodule) or the system library | `w4native` |
| [EDK2](https://github.com/tianocore/edk2) MdePkg libraries | edk2-stable202611 | BSD-2-Clause-Patent | fetched by `scripts/build-uefi.sh` | `W4.efi` |
| [musl](https://musl.libc.org) math functions | 1.2.5 | MIT | `uefi/W4Pkg/Libc/musl` | `W4.efi` |
| Test carts | built from WASM-4 `examples/` | ISC | `tests/carts/*.wasm` | none (test data) |
| Colour palettes | from Lospec | no licence stated, credited | `palettes/` | data shipped next to `w4native` |

A build against the system SDL3 (`-DW4N_SYSTEM_SDL3=ON`, the default) links
SDL dynamically. The distributor of that SDL library carries its notices, so
only §1 and §2 apply to the `w4native` binary itself. The static release
build (`-DW4N_SYSTEM_SDL3=OFF`) contains SDL, so §3 applies as well.

---

## 1. WASM-4 (ISC)

Vendored unmodified in `src/core`: `runtimes/native/src/{runtime,apu,
framebuffer,util}.c`, their headers and `src/backend/wasm_wasm3.c`.

Parts of w4native were adapted from WASM-4's native backends: the cart
footer format and loader (`src/common/cart.c`), the 2bpp-to-RGB composite
loop and the keyboard map (`src/sdl3/main.c`). The test carts in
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
APIs are left out). Unmodified except `m3_compile.c` and `m3_exec.h`: one
fix (an unconditional branch back to a loop with parameters now passes the
operands) and one addition (every loop iteration checks a flag the host
sets to stop a cart that hangs), marked `w4native` in the source and
described in `src/wasm3/README.md`.

Individual source files name Steven Massey, Volodymyr Shymanskyy and, in
`m3_api_uvwasi.c` (compiled, but empty without uvwasi), Colin J. Ihrig.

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

## 3. SDL 3 and the code bundled inside it

The static build compiles SDL 3.4.20 from `third_party/SDL`, unmodified.
SDL's own build options only switch some subsystems off: camera, sensor,
haptic, power, dialog, GPU and tray. This section covers SDL itself plus
every source file with a different copyright holder or licence that the
Linux static build compiles. The list was checked against the build's
`compile_commands.json` and SDL 3.4.20's source. A macOS build compiles a
different set of platform files, all under SDL's zlib licence apart from
hidapi (§3.5), which is listed here for both platforms.

### 3.1 SDL (zlib)

Most of SDL, including contributed drivers that name further copyright
holders in their headers under the same zlib text: Valve Corporation
(`controller_type.c`), Collabora Ltd. (`SDL_evdev_capabilities.c`), Igalia
S.L. (`SDL_x11settings.c`), NVIDIA Corporation (`SDL_x11opengl.c`), Max
Maisel, Mitchell Cairns, Zuiki Inc., Katharine Chui, Bernat Arlandis, Simon
Wood and Michal Malý (hidapi joystick and haptic drivers).

```
Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```

### 3.2 qsort by Gareth McCaughan (zlib) — `src/stdlib/SDL_qsort.c`

```
Copyright (c) 1998-2021 Gareth McCaughan

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any
damages arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented;
   you must not claim that you wrote the original software.
   If you use this software in a product, an acknowledgment
   in the product documentation would be appreciated but
   is not required.

2. Altered source versions must be plainly marked as such,
   and must not be misrepresented as being the original software.

3. This notice may not be removed or altered from any source
   distribution.
```

### 3.3 SDL_gfx rotozoom by Andreas Schiffler (zlib) — `src/video/SDL_rotate.c`

```
Copyright (C) 2001-2011  Andreas Schiffler

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

   1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.

   2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.

   3. This notice may not be removed or altered from any source
   distribution.
```

### 3.4 Math library from FreeBSD / Sun fdlibm — `src/libm/*.c`

```
Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.

Developed at SunPro, a Sun Microsystems, Inc. business.
Permission to use, copy, modify, and distribute this
software is freely granted, provided that this notice
is preserved.
```

`s_isinf.c` and `s_isinff.c` are marked "Public domain."

### 3.5 HIDAPI (BSD-3-Clause option) — `src/hidapi/`

HIDAPI is offered under the GPLv3, a BSD-style licence or the original
HIDAPI licence, at the user's choice. w4native uses it under the
**BSD-style licence**:

```
Copyright (c) 2010, Alan Ott, Signal 11 Software
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

    * Redistributions of source code must retain the above copyright notice,
      this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * Neither the name of Signal 11 Software nor the names of its
      contributors may be used to endorse or promote products derived from
      this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

### 3.6 yuv2rgb by Adrien Descamps (BSD-3-Clause) — `src/video/yuv2rgb/`

```
Copyright (c) 2016, Adrien Descamps
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright notice, this
  list of conditions and the following disclaimer.

* Redistributions in binary form must reproduce the above copyright notice,
  this list of conditions and the following disclaimer in the documentation
  and/or other materials provided with the distribution.

* Neither the name of yuv2rgb nor the names of its
  contributors may be used to endorse or promote products derived from
  this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### 3.7 X11 keysym-to-Unicode table (MIT) — `src/events/imKStoUCS.c`

```
Copyright (C) 2003-2006,2008 Jamey Sharp, Josh Triplett
Copyright © 2009 Red Hat, Inc.
Copyright 1990-1992,1999,2000,2004,2009,2010 Oracle and/or its affiliates.
All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next
paragraph) shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```

### 3.8 EDID parser (MIT) — `src/video/x11/edid-parse.c`

```
Copyright 2007 Red Hat, Inc.

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
on the rights to use, copy, modify, merge, publish, distribute, sub
license, and/or sell copies of the Software, and to permit persons to whom
the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next
paragraph) shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

### 3.9 XSETTINGS client (HPND-style) — `src/video/x11/xsettings-client.c`

```
Copyright © 2001, 2007 Red Hat, Inc.
Copyright 2024 Igalia S.L.

Permission to use, copy, modify, distribute, and sell this software and its
documentation for any purpose is hereby granted without fee, provided that
the above copyright notice appear in all copies and that both that
copyright notice and this permission notice appear in supporting
documentation, and that the name of Red Hat not be used in advertising or
publicity pertaining to distribution of the software without specific,
written prior permission.  Red Hat makes no representations about the
suitability of this software for any purpose.  It is provided "as is"
without express or implied warranty.

RED HAT DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE, INCLUDING ALL
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS, IN NO EVENT SHALL RED HAT
BE LIABLE FOR ANY SPECIAL, INDIRECT OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION
OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

Author:  Owen Taylor, Red Hat, Inc.
```

### 3.10 xdg-user-dirs lookup (MIT) — `src/filesystem/unix/SDL_sysfilesystem.c`

```
Copyright (c) 2007 Red Hat, Inc.

Permission is hereby granted, free of charge, to any person
obtaining a copy of this software and associated documentation files
(the "Software"), to deal in the Software without restriction,
including without limitation the rights to use, copy, modify, merge,
publish, distribute, sublicense, and/or sell copies of the Software,
and to permit persons to whom the Software is furnished to do so,
subject to the following conditions:

The above copyright notice and this permission notice shall be
included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### 3.11 Wayland protocol code (MIT / HPND)

SDL generates client glue code with `wayland-scanner` from the protocol
definitions in `third_party/SDL/wayland-protocols/*.xml`, and compiles it
into the binary. Copyright holders, per protocol:

- `wayland`: © 2008-2011 Kristian Høgsberg; © 2010-2011 Intel Corporation; © 2012-2013 Collabora, Ltd.
- `xdg-shell`: © 2008-2013 Kristian Høgsberg; © 2013 Rafael Antognolli; © 2013 Jasper St. Pierre; © 2010-2013 Intel Corporation; © 2015-2017 Samsung Electronics Co., Ltd; © 2015-2017 Red Hat Inc.
- `alpha-modifier-v1`: © 2024 Xaver Hugl
- `color-management-v1`: © 2019 Sebastian Wick; © 2019 Erwin Burema; © 2020 AMD; © 2020-2024 Collabora, Ltd.; © 2024 Xaver Hugl; © 2022-2025 Red Hat, Inc.
- `cursor-shape-v1`: © 2018 The Chromium Authors; © 2023 Simon Ser
- `fractional-scale-v1`: © 2022 Kenny Levinsen
- `frog-color-management-v1`: © 2023 Joshua Ashton for Valve Software; © 2023 Xaver Hugl
- `idle-inhibit-unstable-v1`: © 2015 Samsung Electronics Co., Ltd
- `input-timestamps-unstable-v1`: © 2017 Collabora, Ltd.
- `keyboard-shortcuts-inhibit-unstable-v1`: © 2017 Red Hat Inc.
- `pointer-constraints-unstable-v1`: © 2014 Jonas Ådahl; © 2015 Red Hat Inc.
- `pointer-gestures-unstable-v1`: no notice in the file; part of the wayland-protocols project (MIT)
- `pointer-warp-v1`: © 2024 Neal Gompa; © 2024 Xaver Hugl; © 2024 Matthias Klumpp; © 2024 Vlad Zahorodnii
- `primary-selection-unstable-v1`: © 2015, 2016 Red Hat
- `relative-pointer-unstable-v1`: © 2014 Jonas Ådahl; © 2015 Red Hat Inc.
- `tablet-v2`: © 2014 Stephen "Lyude" Chandler Paul; © 2015-2016 Red Hat, Inc.
- `text-input-unstable-v3`: © 2012, 2013 Intel Corporation; © 2015, 2016 Jan Arne Petersen; © 2017, 2018 Red Hat, Inc.; © 2018 Purism SPC (HPND-style text below)
- `viewporter`: © 2013-2016 Collabora, Ltd.
- `xdg-activation-v1`: © 2020 Aleix Pol Gonzalez; © 2020 Carlos Garnacho
- `xdg-decoration-unstable-v1`: © 2018 Simon Ser
- `xdg-dialog-v1`: © 2023 Carlos Garnacho
- `xdg-foreign-unstable-v2`: © 2015-2016 Red Hat Inc.
- `xdg-output-unstable-v1`: © 2017 Red Hat Inc.
- `xdg-toplevel-icon-v1`: © 2023-2024 Matthias Klumpp; © 2024 David Edmundson

All except `text-input-unstable-v3` use this licence:

```
Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next
paragraph) shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```

`text-input-unstable-v3`:

```
Permission to use, copy, modify, distribute, and sell this software and its
documentation for any purpose is hereby granted without fee, provided that
the above copyright notice appear in all copies and that both that copyright
notice and this permission notice appear in supporting documentation, and
that the name of the copyright holders not be used in advertising or
publicity pertaining to distribution of the software without specific,
written prior permission.  The copyright holders make no representations
about the suitability of this software for any purpose.  It is provided "as
is" without express or implied warranty.

THE COPYRIGHT HOLDERS DISCLAIM ALL WARRANTIES WITH REGARD TO THIS SOFTWARE,
INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS, IN NO
EVENT SHALL THE COPYRIGHT HOLDERS BE LIABLE FOR ANY SPECIAL, INDIRECT OR
CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE,
DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE
OF THIS SOFTWARE.
```

### 3.12 Public-domain and CC0 code in SDL (no conditions, listed for credit)

- `src/stdlib/SDL_malloc.c`: dlmalloc 2.8.6 by Doug Lea, CC0 1.0.
- `src/video/stb_image.h`, used by `SDL_stb.c`: stb_image 2.30 by Sean Barrett, public domain (or MIT, at the user's choice).
- `src/video/miniz.h`, used for PNG writing: miniz 1.15 by Rich Geldreich, public domain / Unlicense. Its PNG writer is by Alex Evans, public domain.
- `src/stdlib/SDL_strtokr.c` and parts of `SDL_qsort.c`: adapted from PDCLib, CC0 1.0.
- `src/stdlib/SDL_crc16.c`, `SDL_crc32.c`: public-domain CRC implementations.
- `src/stdlib/SDL_murmur3.c`: public-domain MurmurHash3 (algorithm by Austin Appleby).
- `src/time/SDL_time.c`: civil-date algorithms by Howard Hinnant, public domain.
- `src/video/SDL_blit_slow.c`: half-float conversion from a public-domain gist by Fabian Giesen (rygorous).

---

## 4. UEFI build (`W4.efi`)

`W4.efi` contains §1 and §2 plus the two components below. It contains no
SDL code, so §3 doesn't apply to it.

### 4.1 EDK2 (BSD-2-Clause-Patent)

`W4.efi` is built with the EDK2 build system and statically links its
MdePkg libraries: the UEFI application entry point, BaseLib,
BaseMemoryLib, PrintLib, MemoryAllocationLib, UefiLib, DevicePathLib and the
boot, runtime and DXE services table libraries. EDK2 itself isn't part of this
repository; `scripts/build-uefi.sh` fetches it.

```
Copyright (c) 2019, TianoCore and contributors.  All rights reserved.

SPDX-License-Identifier: BSD-2-Clause-Patent

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

Subject to the terms and conditions of this license, each copyright holder
and contributor hereby grants to those receiving rights under this license
a perpetual, worldwide, non-exclusive, no-charge, royalty-free, irrevocable
(except for failure to satisfy the conditions of this license) patent
license to make, have made, use, offer to sell, sell, import, and otherwise
transfer this software, where such license applies only to those patent
claims, already acquired or hereafter acquired, licensable by such copyright
holder or contributor that are necessarily infringed by:

(a) their Contribution(s) (the licensed copyrights of copyright holders and
    non-copyrightable additions of contributors, in source or binary form)
    alone; or

(b) combination of their Contribution(s) with the work of authorship to
    which such Contribution(s) was added by such copyright holder or
    contributor, if, at the time the Contribution is added, such addition
    causes such combination to be necessarily infringed. The patent license
    shall not apply to any other combinations which include the
    Contribution.

Except as expressly stated above, no rights or licenses from any copyright
holder or contributor is granted under this license, whether expressly, by
implication, estoppel or otherwise.

DISCLAIMER

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

### 4.2 musl (MIT) — `uefi/W4Pkg/Libc/musl/`

These files are unmodified from musl 1.2.5: `ceil`, `ceilf`, `floor`,
`floorf`, `trunc`, `truncf`, `rint`, `rintf`, `powf` with its data tables,
and the `__math_*f` error helpers. They come with the internal headers
`libm.h`, `fp_arch.h`, `powf_data.h` and `exp2f_data.h`. `libm.h` has one
added line, an include of the `hidden` visibility macro. The full musl
copyright file is in `uefi/W4Pkg/Libc/musl/COPYRIGHT`.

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
optimized-routines; the same code is in glibc. That is why `W4.efi`
reproduces the desktop build's audio hashes.

## 5. Colour palettes (`palettes/`)

The 140 four-colour `.hex` palettes come, unmodified, from the
[Lospec Palette List](https://lospec.com/palette-list/). Lospec states no
licence for them. Each palette is credited to its author, with a link, in
[palettes/CREDITS.md](palettes/CREDITS.md), which is installed alongside the
palettes.

## 6. Not included

- Build tools: CMake, the C compiler, clang/wasm-ld for `scripts/build-carts.sh`, `wayland-scanner`, the EDK2 BaseTools, QEMU, OVMF and the UEFI Shell used by `tests/run-uefi.sh`. Using them adds no code from them to w4native beyond what is listed above.
- Runtime system libraries the static SDL build loads at run time if present: libc, X11/Xext/Xrandr/…, Wayland, libdecor, xkbcommon, EGL/GL/Vulkan, PipeWire, PulseAudio, ALSA, libudev, dbus. They are part of the user's OS and are not shipped with w4native.
