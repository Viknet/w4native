# w4native

A small standalone player for [WASM-4](https://wasm4.org) carts, with no browser. It targets Linux and macOS (x86-64 and ARM64), and later bare-metal UEFI.

It reuses the upstream WASM-4 C core and the wasm3 interpreter unchanged (`third_party/wasm4`, a pinned submodule) and adds new frontends:

| Target | Path | Status |
|---|---|---|
| `w4native` | `src/sdl3/` | SDL3: window, integer scaling, HiDPI, audio, gamepads, savestates |
| `w4native-headless` | `src/headless/` | deterministic runner; golden hashes for every build |
| UEFI | `uefi/` | planned (stage 2) |

## Build

```
git submodule update --init third_party/wasm4
git -C third_party/wasm4 submodule update --init runtimes/native/vendor/wasm3
cmake -S . -B build            # Release + LTO; needs SDL3 (system package)
cmake --build build -j
ctest --test-dir build         # golden hash test (headless runner)
```

- Use `-DW4N_SDL3=OFF` to build only the headless runner.
- Rebuild the test carts from the upstream C examples with `scripts/build-carts.sh` (needs clang and wasm-ld).

### Release / packaging

```
cmake -S . -B build-rel -DCMAKE_BUILD_TYPE=MinSizeRel -DW4N_SYSTEM_SDL3=OFF   # static SDL3 (third_party/SDL)
cmake --build build-rel -j --target w4native
```

| Platform | Result | Status |
|---|---|---|
| Linux x86-64 | 2.3 MB stripped static binary, needs only glibc/libm; SDL loads X11/Wayland/PipeWire/ALSA at runtime | built and tested |
| Linux aarch64 | same build on an ARM64 host (or a cross toolchain) | not built yet |
| macOS | `w4native.app`; universal binary with `-DCMAKE_OSX_ARCHITECTURES="x86_64;arm64"` | not built yet (needs a Mac) |

For the static build: `git submodule update --init --depth 1 third_party/SDL` (pinned to release-3.4.20).

## Run

```
build/w4native cart.wasm [--scale N] [--fullscreen] [--vsync on|off|auto] [--mute]
build/w4native -              # cart from stdin
build/w4native cart.wasm --palettes ~/Projects/palettes [--palette 2bit-demichrome]
```

Display palettes:
- `--palettes DIR`, or the `W4N_PALETTES` environment variable, loads every `*.hex` file in `DIR`. These are Lospec-style files with exactly 4 `RRGGBB` lines, in file order (line 1 = WASM-4 colour 1). They're sorted by name.
- `]` and `[` cycle through them, with the cart's own palette as one stop in the cycle. `\` reverses the colour order (useful when a file runs dark→light), and `0` returns to the cart palette.
- The palette's name and colour swatches show for 2 s at the top of the picture.
- The override only changes the display: cart memory, savestates and the golden hashes are unaffected.

With no argument, `w4native` boots a cart bundled into its own executable, in the upstream `w4 bundle` format: the cart, a `"CART"` magic, a 128-byte title and the cart length. Bundled carts save to the per-user data directory; other carts save to `<cart>.disk`.

| Keys | |
|---|---|
| Player 1 | arrows, X/V/K/Space = X, Z/C/Y/W/J = Z |
| Player 2 | E/S/D/F, LShift/Tab = X, A/Q = Z |
| Gamepads | up to 4, hot-plug; D-pad or left stick, South/West = X, East/North = Z |
| F11 / Alt+Enter | fullscreen |
| 2 / 4 | save / load state |
| R | reboot cart |
| F9 | screenshot (PNG) |
| ] / [ | next / previous display palette |
| \ | reverse the palette's colour order |
| 0 | back to the cart's own palette |

## Tests

`tests/run.sh <runner>` runs each cart in `tests/carts/` for 1500 frames with `tests/input/<cart>.txt`. It compares hashes of every video frame and of all APU output against `tests/golden/hashes.txt`. The hashes are identical across GCC and clang and with or without optimization and LTO. The UEFI build must reproduce them too.
