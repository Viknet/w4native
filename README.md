# w4native

[![build](https://github.com/Viknet/w4native/actions/workflows/build.yml/badge.svg)](https://github.com/Viknet/w4native/actions/workflows/build.yml)

A small standalone player for [WASM-4](https://wasm4.org) fantasy-console
carts, with no browser. It runs on Linux, macOS and Windows, on x86-64 and
ARM64, and on bare PC firmware (UEFI).

- **Small and self-contained:** on Linux a ~180 KB static binary with no library dependencies at all, not even libc; it runs on any distribution. On Windows a ~200 KB `w4native.exe` that needs no C runtime and no installer.
- **Upstream core:** the [WASM-4 runtime core](https://github.com/aduros/wasm4/tree/main/runtimes/native) and the [wasm3](https://github.com/wasm3/wasm3) interpreter, included in this repository. wasm3 is extended to **WebAssembly 2.0 without SIMD** and passes the official 2.0 core test suite (see [src/wasm3/README.md](src/wasm3/README.md)), so carts from newer toolchains run too.
- **Own platform layers:** Wayland or X11 and PipeWire, PulseAudio or ALSA on Linux; AppKit and Core Audio on macOS; Win32, WASAPI and XInput on Windows. Integer scaling, HiDPI, fullscreen, audio, up to 4 gamepads with hot-plug, savestates, screenshots.
- **Display palettes:** swap the 4 colours on the fly; 140 palettes from [Lospec](https://lospec.com/palette-list/) are included.
- **Bundled carts:** boots carts bundled with `w4 bundle`.
- **UEFI build:** `W4.efi` boots carts on a PC from a USB stick, with no operating system (x86-64, no sound yet), with a small launcher to browse the stick. See [docs/UEFI.md](docs/UEFI.md).

## Usage

```
w4native cart.wasm [rom] [--scale N] [--fullscreen] [--mute]
                   [--palettes DIR] [--palette NAME]
w4native -          # read the cart from stdin
w4native            # the cart bundled into the executable, else the cart browser
```

Without a cart, w4native opens its **cart browser**: folders and `.wasm` files, starting in the folder of the last cart played. Esc (or a gamepad's Start) during a game opens the **pause menu**: resume, save or load state, reset, open another cart, display palette, fullscreen, quit. On macOS, File ▸ Open (Cmd+O) also picks a cart; on Windows, Ctrl+O opens the system's file dialog, and a cart dropped on the window (or on `w4native.exe`) plays.

**Carts that load a file**, such as the Game Boy emulator [wasm4-metaboy](https://github.com/klknn/wasm4-metaboy), work too: `w4native metaboy.wasm game.gb` hands the cart its ROM, and **Load ROM…** in the pause menu picks another one. w4native gives a cart as much memory as it declares (WASM-4 carts have 64 KiB; metaboy asks for 2 MiB, up to 16 MiB is allowed) and, after its `start`, copies the file to the address its `getRomBuffer` export returns and calls its `loadRom(size)` export, as metaboy's web page does.

| Keys | |
|---|---|
| Player 1 | arrows; X / V / K / Space = **X**; Z / C / Y / W / J = **Z** |
| Player 2 | E S D F; LShift / Tab = **X**; A / Q = **Z** |
| Gamepads | D-pad or left stick; South / West = **X**, East / North = **Z** |
| Mouse | used by carts that read it; in the menus a click chooses a line |
| Esc, gamepad Start / Select | pause menu (for a cart that loads a file, like wasm4-metaboy, Select / Start are gamepad 2's **X** / **Z** – its Game Boy Select / Start – and the menu is Guide or Start+Select together) |
| Menus | arrows or D-pad; Enter / Space / X choose; Backspace / Z go back (a folder up); Esc close; Page Up / Down, Home / End |
| F11, Alt+Enter | toggle fullscreen |
| 2 / 4 | save / load state |
| R | reboot the cart |
| F9 | screenshot (`w4-<time>.png` in the current directory) |
| ] / [ | next / previous display palette |
| \ | reverse the palette's colour order |
| 0 | back to the cart's own palette |

- **Saves:** a cart's 1 KiB disk is saved as `<cart>.disk` next to the cart. For bundled carts it goes in the per-user data directory instead (`~/.local/share/w4native` on Linux, `~/Library/Application Support/w4native` on macOS, `%APPDATA%\w4native` on Windows), which also remembers the browser's last folder.
- **Errors:** a cart that can't be loaded or stops with an error shows the reason, then the browser; the player keeps running.
- **Palettes:**
  - They're read from `--palettes DIR`, the `W4N_PALETTES` environment variable, or the `palettes/` folder installed with w4native.
  - A palette file holds exactly four `RRGGBB` lines; line 1 becomes WASM-4 colour 1.
  - `--palette NAME` (a file name without `.hex`) picks one at start.
  - A palette changes only what's displayed: the cart, its saves and savestates are untouched.
- **Pacing:** the game runs at 60 frames per second. On Linux a timer drives it and the picture is shown when the display is ready for it; on macOS frames follow the display's refresh (on a 60 Hz display, exactly one game frame per refresh), with a timer only while the window is hidden. On Windows a high-resolution timer drives it; on a 60 Hz display each frame starts just after the vertical blank (from the compositor's timing), so every refresh shows exactly one new frame.
- **Linux environment variables:** `W4N_VIDEO=wayland|x11` and `W4N_AUDIO=pulse|alsa|none` pick the backend (default: Wayland, then X11; PulseAudio protocol, then ALSA); `W4N_DEBUG=1` logs what was chosen; `W4N_STATS=1` prints frame timings (cart, render, hand-off) and pacing (game frames per shown frame, longest gap) every 5 seconds; `W4N_INPUT=FILE` plays an input script (the format of `tests/input/`) into the gamepads for testing; On X11 the X server scales the picture (RENDER) and shows each frame at the display's vertical blank (Present); `W4N_X11_NOPRESENT=1` draws straight to the window instead, `W4N_X11_NORENDER=1` scales on the CPU. On GNOME, which only draws window frames for programs using libdecor, the window has no title bar; F11 and the keys work as usual.
- **Windows:** gamepads are XInput pads (Xbox and compatible; others through Steam Input or a similar XInput layer). `W4N_AUDIO=none` turns sound off, `W4N_DEBUG=1` logs the sound and pacing used, `W4N_INPUT=FILE` plays an input script, as on Linux. Started from a command prompt, `--help` and errors print there; started from Explorer, an error that stops w4native from starting shows in a message box.

## Downloads

Builds for Linux (x86-64, arm64), macOS (universal), Windows (x86-64, arm64) and UEFI are on the [Releases](https://github.com/Viknet/w4native/releases) page; every CI run also keeps them as artifacts. See [docs/RELEASING.md](docs/RELEASING.md).

## Building

Everything is in this repository: no submodules, nothing downloaded, no libraries to install.

- **Linux:** a C compiler (gcc or clang) and GNU make. The repository's own small libc is used, so no glibc, musl or kernel headers are needed.
- **macOS:** the Xcode command line tools (`xcode-select --install`).
- **Windows:** LLVM (clang, lld, llvm-dlltool: `winget install LLVM.LLVM`) and GNU make (`winget install ezwinports.make`), run from Git Bash (or MSYS2). No Visual Studio or Windows SDK: the build uses the repository's own libc and declares the Win32 functions it calls; import libraries come from `src/windows/lib/*.def`. LLVM can also build the Windows binaries on Linux or macOS: `make TARGET=x86_64-windows` (or `aarch64-windows`).
- **UEFI:** clang and lld, on any host. QEMU, OVMF and mtools for the UEFI test.

```
git clone https://github.com/Viknet/w4native
cd w4native

make -j                 # build/<arch>/w4native and w4native-headless (macOS: build/macos/w4native.app)
make test               # golden-hash test
build/x86_64/w4native tests/carts/watris.wasm

make install            # Linux: PREFIX=/usr/local, DESTDIR=... supported
                        # (Windows: build/windows-<arch>/w4native.exe runs in place, with palettes/)
make uefi               # build/uefi/W4.efi and Launcher.efi
make test-uefi          # golden-hash test of W4.efi in QEMU
make stick              # build/stick: files for a bootable USB stick
```

- **Cross-compiling Linux binaries:** `make TARGET=aarch64-linux-gnu CC=clang` (needs lld).
- **macOS:** the app is universal (arm64 and x86_64) for macOS 11 and later.

Tested so far on Linux x86-64 (Wayland and X11, PipeWire and ALSA), on Windows 11 x86-64 and on a PC with the UEFI build. The Windows ARM64 build is tested in CI only. The macOS build hasn't been tried on a Mac yet beyond CI.

## Tests

`w4native-headless` runs a cart deterministically, without a window or audio, and hashes every video frame and all audio output. `tests/run.sh` runs the carts in `tests/carts/` for 1500 frames with scripted input from `tests/input/`, then compares the hashes with `tests/golden/hashes.txt`. The hashes match across GCC and Clang, x86-64 and ARM64, Linux, macOS, Windows and UEFI.

`make spec-test` runs the official WebAssembly 2.0 core test suite against the interpreter (development only: it downloads the suite and needs wabt or wasm-tools; see [src/wasm3/README.md](src/wasm3/README.md)).

To rebuild the test carts from the upstream examples, run `scripts/build-carts.sh` (needs clang and wasm-ld).

## License

w4native is released under the [ISC License](LICENSE), the same licence as WASM-4. It's as permissive as MIT: the only condition is to keep the copyright notice.

Third-party code (the WASM-4 core, wasm3 and musl's math functions) and the Lospec palettes are covered by their own permissive licences or credits; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [palettes/CREDITS.md](palettes/CREDITS.md). Ship `THIRD_PARTY_NOTICES.md` with any binary you distribute.

w4native is an independent project, not affiliated with WASM-4.
