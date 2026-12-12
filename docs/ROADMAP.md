# UEFI player: planned work

Notes for W4.efi features that are designed but not built yet.

## Keyboard: real key releases

**Problem.** UEFI keyboards (`SimpleTextInputEx`) report presses and
typematic repeats but never releases. W4.efi guesses: a key counts as held
until its repeats stop, or for `-kbhold` ms (600) if it never repeats. That
adds 70–150 ms of lag on release, makes a tap a 600 ms hold, and allows
only one held key at a time, since only the last key pressed repeats.

**Approach.** Read the hardware ourselves where it reports releases, and
keep the guessing as the fallback for anything else. For each keyboard,
the firmware's driver is disconnected (`DisconnectController`) and
reconnected on every exit path, so the Shell or firmware gets its keyboard
back.

| Keyboard | How | Releases |
|---|---|---|
| USB (external keyboards, wireless dongles) | Like the XInput pads: claim the HID boot-keyboard interface (class 3/1/1) on `UsbIo`, `SET_PROTOCOL(boot)` + `SET_IDLE(0)`, async interrupt transfer, 8-byte reports (modifiers + 6 keys) | exact, 6 keys at once |
| PS/2 / i8042 (built-in keyboards: the GPD Win Max 2 is "AT Translated Set 2" on port 0x60) | Poll ports 0x64/0x60 every frame, decode set-1 scancodes (break = bit 7, `E0` prefix) | exact, all keys |
| anything else (Bluetooth, odd firmware) | current `SimpleTextInputEx` guessing | guessed |

W4.efi then generates the keys menus need itself (US layout to
`INPUT_KEY`, its own typematic repeat), so menus, hotkeys, Esc and Ctrl+C
work the same with every source.

**Steps.**

1. **Survey (`-info`).** List every keyboard handle with its device path
   (USB class/protocol, ACPI `PNP0303` for i8042) and the driver that owns it
   (`OpenProtocolInformation`). Then try a disconnect + reconnect and log
   whether the firmware allows it. Run on the GPD before writing drivers:
   AMI's drivers may not be EDK2's `UsbKbDxe`/`Ps2KeyboardDxe`.
2. **Key source layer** in `Input.c`: raw key down/up events (USB HID usage
   codes as the common code set) → per-player button state + menu keys
   with repeat. The current heuristic becomes one source.
3. **USB HID keyboards.** Reuses the pad transfer code; QEMU tests it with
   `-device usb-kbd`.
4. **i8042.** After disconnecting the firmware driver, nothing else reads
   port 0x60. If the disconnect is refused, stay on the fallback; never
   race the firmware for the port. QEMU's default PS/2 keyboard tests it.
5. **Tests.** QEMU `sendkey KEY HOLD_MS` holds a key for a known time: the
   probe cart that counts frames with X held must count ~HOLD_MS/16.7
   frames (today it always counts 36). Two keys held together must both
   count.
6. **Docs:** drop "Keyboard limits"; `-kbhold` stays for the fallback.

**Risks.**
- If W4.efi exits without reconnecting, the keyboard stays dead until
  reboot, so the reconnect runs on every path: Exit, Power off, Ctrl+C and
  fatal errors.
- Firmware that still reads the i8042 from SMM can steal a byte, and a
  lost release would leave a key stuck. Guard: a key held for more than
  a minute without repeat activity counts as released.

## Battery: shut down before it's empty

**Problem.** In boot services nothing watches the battery: the GPD Win Max 2
keeps running until the pack's protection circuit cuts power. The cells
are protected from over-discharge, but a pack left empty for days or weeks
keeps self-discharging and may refuse to charge afterwards.

**What UEFI offers:** nothing. There is no battery protocol in the UEFI or
PI specs; AMI's private ones are undocumented. Battery data is in ACPI: the
battery device (`PNP0C0A`) has `_BIF`/`_BIX`/`_BST` methods, which are AML
code that reads registers of the embedded controller (`PNP0C09`). Without
an OS, nobody runs that code.

**Options.**

1. **Read the EC directly** (preferred). Decompile the DSDT (`iasl -d`;
   needs root: `sudo cat /sys/firmware/acpi/tables/DSDT`), find the EC
   `OperationRegion` fields that `_BST` returns (remaining capacity,
   voltage, charging state) and the AC adapter's `_PSR`, then read them
   with the ACPI EC protocol: ports 0x66/0x62, read command 0x80, with
   timeouts and read-only. Check the values against Linux
   (`/sys/class/power_supply/BAT0`, `ec_sys` debugfs) on the same machine.
   Machine-specific: a table keyed by DMI vendor/product (from SMBIOS); other
   machines show "battery unknown".
2. **Run the AML** with ACPICA (Intel's interpreter, BSD-style licence):
   works on most laptops but adds a few hundred KB of complex code.

**Behaviour.**

- battery level in the pause menu;
- a warning overlay at 10 %;
- at 5 % (or below a voltage floor) on battery: flush saves and power off;
- for every machine, including those without battery data, an idle
  power-off: no input for N minutes (default 15) → flush saves → power off.

Known for the GPD Win Max 2 (G1619-04, BIOS 1.05): ACPI battery `BAT0`,
AC adapter `ADP1` (`ACPI0003`), EC `PNP0C09`, 4-cell Li-ion
(15.4 V minimum design voltage).
