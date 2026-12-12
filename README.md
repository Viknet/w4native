# w4native

[![build](https://github.com/Viknet/w4native/actions/workflows/build.yml/badge.svg)](https://github.com/Viknet/w4native/actions/workflows/build.yml)

A small standalone player for [WASM-4](https://wasm4.org) fantasy-console
carts, with no browser. It runs on Linux and macOS, on x86-64 and ARM64.

- **Small:** a 2.3 MB static binary, about 1–5 % of one CPU core, ~20 MB of private memory.
- **Upstream core:** the [WASM-4 runtime core](https://github.com/aduros/wasm4/tree/main/runtimes/native) and the [wasm3](https://github.com/wasm3/wasm3) interpreter, unchanged.
- **SDL3 frontend:** integer scaling, HiDPI, fullscreen, audio, up to 4 gamepads with hot-plug, savestates, screenshots.
- **Display palettes:** swap the 4 colours on the fly; 140 palettes from [Lospec](https://lospec.com/palette-list/) are included.
- **Bundled carts:** boots carts bundled with `w4 bundle`.
- **UEFI build:** `W4.efi` boots carts on a PC from a USB stick, with no operating system (x86-64, no sound yet). See [docs/UEFI.md](docs/UEFI.md).

## Usage

```
w4native cart.wasm [--scale N] [--fullscreen] [--vsync on|off|auto] [--mute]
                   [--palettes DIR] [--palette NAME]
w4native -          # read the cart from stdin
w4native            # run the cart bundled into the executable
```

| Keys | |
|---|---|
| Player 1 | arrows; X / V / K / Space = **X**; Z / C / Y / W / J = **Z** |
| Player 2 | E S D F; LShift / Tab = **X**; A / Q = **Z** |
| Gamepads | D-pad or left stick; South / West = **X**, East / North = **Z** |
| Mouse | used by carts that read it |
| F11, Alt+Enter | toggle fullscreen (Esc leaves it) |
| 2 / 4 | save / load state |
| R | reboot the cart |
| F9 | screenshot (`w4-<time>.png` in the current directory) |
| ] / [ | next / previous display palette |
| \ | reverse the palette's colour order |
| 0 | back to the cart's own palette |

- **Saves:** a cart's 1 KiB disk is saved as `<cart>.disk` next to the cart. For bundled carts it goes in the per-user data directory instead.
- **Palettes:**
  - They're read from `--palettes DIR`, the `W4N_PALETTES` environment variable, or the `palettes/` folder installed with w4native.
  - A palette file holds exactly four `RRGGBB` lines; line 1 becomes WASM-4 colour 1.
  - `--palette NAME` (a file name without `.hex`) picks one at start.
  - A palette changes only what's displayed: the cart, its saves and savestates are untouched.
- **Pacing:** on a ~60 Hz display, frames follow vsync. Otherwise a 60 Hz timer drives them. `--vsync` overrides this.

## Downloads

Builds for Linux (x86-64, arm64), macOS (universal) and UEFI are on the [Releases](https://github.com/Viknet/w4native/releases) page; every CI run also keeps them as artifacts. See [docs/RELEASING.md](docs/RELEASING.md).

## Building

You need CMake ≥ 3.20, a C11 compiler and Git. For the default build, also install SDL3 ≥ 3.2 (`sdl3` on Arch, `libsdl3-dev` on Debian/Ubuntu, `brew install sdl3` on macOS).

```
git clone --recurse-submodules=third_party/wasm4 https://github.com/Viknet/w4native
cd w4native
git -C third_party/wasm4 submodule update --init runtimes/native/vendor/wasm3

cmake -S . -B build
cmake --build build -j
ctest --test-dir build          # golden-hash test
build/w4native tests/carts/watris.wasm
```

**Portable release build.** This build links SDL 3.4.20 statically from a submodule. On Linux the binary needs only glibc; SDL loads X11 or Wayland and PipeWire, PulseAudio or ALSA at run time.

```
git submodule update --init --depth 1 third_party/SDL
cmake -S . -B build-rel -DCMAKE_BUILD_TYPE=MinSizeRel -DW4N_SYSTEM_SDL3=OFF
cmake --build build-rel -j --target w4native
cmake --install build-rel --prefix /usr/local     # optional
```

- **macOS:** the build produces `w4native.app`, with the palettes inside the bundle. Add `-DCMAKE_OSX_ARCHITECTURES="x86_64;arm64"` for a universal binary.
- **Headless runner:** `-DW4N_SDL3=OFF` builds only `w4native-headless`.
- **Build types:** `Debug` builds also log diagnostics (renderer, pacing mode, gamepad assignment).

Tested so far on Linux x86-64 (X11 and Wayland). The Linux ARM64 and macOS builds use the same code but haven't been tried on real hardware yet.

## Tests

`w4native-headless` runs a cart deterministically, without a window or audio, and hashes every video frame and all audio output. `tests/run.sh` runs the carts in `tests/carts/` for 1500 frames with scripted input from `tests/input/`, then compares the hashes with `tests/golden/hashes.txt`. The hashes match across GCC and Clang, at every optimization level, with or without LTO.

To rebuild the test carts from the upstream examples, run `scripts/build-carts.sh` (needs clang and wasm-ld).

## License

w4native is released under the [ISC License](LICENSE), the same licence as WASM-4. It's as permissive as MIT: the only condition is to keep the copyright notice.

Third-party code (the WASM-4 core, wasm3, SDL3 and the code bundled in SDL) and the Lospec palettes are covered by their own permissive licences or credits; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [palettes/CREDITS.md](palettes/CREDITS.md). Ship `THIRD_PARTY_NOTICES.md` with any binary you distribute.

w4native is an independent project, not affiliated with WASM-4.
