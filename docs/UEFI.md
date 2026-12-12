# w4native for UEFI (`W4.efi`)

`W4.efi` plays WASM-4 carts on a PC with no operating system: it is a
UEFI application, booted from a USB stick or started from the UEFI Shell.
It uses the same upstream core and wasm3 interpreter as the desktop build,
and reproduces its golden hashes. x86-64 only, no sound yet.

## USB stick

```sh
scripts/build-uefi.sh -b RELEASE          # first run fetches EDK2 (~400 MB)
scripts/make-stick.sh ~/w4stick ~/my-carts/
```

Copy the contents of `~/w4stick` to the root of a FAT32-formatted stick,
then boot the PC from it (boot menu key, often F12, F11 or Esc).
**Secure Boot must be off.**

```
\EFI\BOOT\BOOTX64.EFI     W4.efi (or the UEFI Shell with --shell)
\carts\*.wasm             listed by the cart picker
\carts\*.disk             saves, next to their cart
\w4native\palettes\*.hex  display palettes
\w4native\w4native.log    written on exit: what W4.efi found and did
```

Carts are listed from `\carts\` on every FAT volume the firmware can read,
and from the folder W4.efi is in. A cart bundled into `W4.efi` (upstream
`w4 bundle`, or appended as described in the desktop README) starts
directly without the picker.

## Running from the UEFI Shell

```
W4.efi [options] [cart.wasm]
W4.efi -headless cart.wasm [-frames N] [-input script.txt] [-every K] [-out file]
W4.efi -version
```

| Option | |
|---|---|
| `-mode N` / `-mode keep` | GOP video mode (default: the display's native mode from EDID, else the largest) |
| `-palette NAME` | start with a palette from `\w4native\palettes\` |
| `-kbfirmware` | leave all keyboards to the firmware (see Keyboards below) |
| `-kbhold MS` | firmware keyboards: how long a key counts as held before its first repeat (600) |
| `-blt` | present with GOP Blt instead of writing the framebuffer |
| `-nowc` | don't make the framebuffer write-combining |
| `-slowpresent MS` | add MS to every frame shown (testing frame skipping) |
| `-wcbsp`, `-wcdebug` | write-combining on this CPU only / trace its steps on screen |
| `-info` | more detail in the log: GOP modes, MTRR and PAT state, and a keyboard test (each keyboard is detached for 4 s while the screen asks for key presses) |

`-headless` prints the same `W4HASH` line as `w4native-headless`;
`-out` appends it in the format of `tests/golden/hashes.txt`.

## Controls

| | |
|---|---|
| Gamepad (Xbox 360 / XInput, USB) | D-pad or left stick = arrows (in games and menus); A / X = **X** (Enter in menus), B / Y = **Z** (Esc in menus); Start, Back or Guide = menu; LB / RB = load / save state. Players 1–4 in the order found. |
| Keyboard, player 1 | arrows; X / V / K / Space = **X**; Z / C / Y / W / J = **Z** |
| Keyboard, player 2 | E S D F; Tab = **X**; A / Q = **Z** |
| Esc | pause menu: resume, save / load state, reset, palette, cart list, exit, power off |
| `]` `[` `\` `0` | next / previous palette, reverse colours, cart palette |
| 2 / 4, R | save / load state, reset (as in the official WASM-4 player) |
| F5 / F6 | previous / next video mode |
| F7 | how frames reach the screen: write-combining via MTRR → via PAT → uncached → GOP Blt → … |
| Ctrl+C | exit W4.efi |
| Mouse, touchpad, touch screen | pointer for carts that use it (a cursor is drawn) |

F5–F7 show the mode, resolution, scale and present path, with the average
time to show a frame and the time the cart's own code takes per frame, at
the bottom of the picture for 4 seconds. A choice
that fails falls back to Blt and says so. The log records each change; the
choice isn't saved, so pass `-mode N`, `-blt` or `-nowc` to keep one.

**Keyboards.** UEFI's keyboard interface reports key presses and repeats,
never releases. So W4.efi detaches the firmware driver from built-in PS/2
keyboards and USB keyboards and reads them itself: real releases, several
keys at once. They're handed back to the firmware on exit. Keyboards it
can't read this way (or all of them, with `-kbfirmware`) go through the
firmware: a key counts as held until its repeats stop, or for `-kbhold` ms,
so a tap is a short hold and only one key can be held at a time. USB mice
with extra keys stay with the firmware, so their pointer keeps working.
Other gamepads (Xbox One and newer, DualShock, generic HID) aren't
supported yet.

## How it works

- **Video:** the physical GOP, scaled by the largest whole factor and
  centred. Framebuffers are uncached as the firmware leaves them (~175 MB/s
  on the test machine), so W4.efi makes it write-combining with an MTRR,
  else through the page tables (PAT), and writes changed rows with
  `rep movsq`. Without WC it falls back to GOP Blt. Mode, MTRRs and page
  tables are restored on exit. GOP has no vsync and no page flipping, so a
  tear line can show while a frame is copied; W4.efi keeps it short by
  writing only the rows that changed. `-info` logs the panel's refresh rate
  (EDID) and whether the legacy VGA retrace bit follows the display.
- **Timing:** the TSC, measured against the firmware's Timestamp counter
  (or `Stall` when there is none), frames every 1/60 s on absolute deadlines: a timer
  event for the coarse wait (1–10 ms firmware ticks), then a spin. The
  firmware watchdog is disarmed. When showing frames is too slow to keep
  up (an uncached framebuffer, a slow Blt), W4.efi still runs the game
  every 1/60 s and skips showing up to 3 frames in a row, so the game
  keeps its speed and only the display rate drops; only more than 4
  frames behind does it give up and slow down. The log counts the frames
  not shown.
- **Saves** are written 1 s after a cart changes its disk, and when
  leaving the cart; if the cart's volume is read-only they go to
  `\w4native\saves\`.
- **Errors:** a wasm trap shows the reason on screen and returns to the
  cart list. The log has the details.
- **Hung carts:** a cart whose code runs 10 s without finishing a frame
  (or its start) is stopped and reported like a trap. When a frame has
  already taken over 1 s, pressing Esc or the pad's Start / Back stops it
  at once. wasm3 checks a stop flag on every loop iteration (a small patch,
  see `cmake/PatchWasm3.cmake`); a timer sets it. The log also records the
  cart's average and worst time per frame.

## Development

```sh
scripts/build-uefi.sh            # DEBUG build; EDK2_DIR=... reuses an edk2 checkout
scripts/build-uefi.sh shell      # the UEFI Shell, for the tests
tests/run-uefi.sh                # golden hashes in QEMU/OVMF (~20 s)
scripts/run-uefi.sh -g -u        # QEMU window with USB keyboard/mouse/tablet; args go to W4.efi
```

`run-uefi.sh` needs QEMU, OVMF and mtools. On some hosts OVMF hangs
in early boot under KVM now and then; the test retries, and `NOKVM=1`
uses software emulation instead.

Sources are in `uefi/W4Pkg/`: `W4Core` builds the upstream core and wasm3,
`Libc` is the small freestanding C library they need (with a few musl math
functions), `App` is the player.
