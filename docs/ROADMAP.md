# UEFI player: planned work

Notes for W4.efi features that are designed but not built yet.

## Keyboard: real key releases (done)

Built in `RawKbd.c`, following a `-info` survey on the GPD Win Max 2 (AMI
5.24): "AMI PS/2 Driver" and "AMI USB Hid Driver" both detach and reattach
cleanly; the i8042 delivers set-1 bytes with releases; USB keyboards accept
boot protocol (also the MelGeek dongle, whose keyboard interface is
subclass 0). See docs/UEFI.md, "Keyboards".

Possible later work: keyboards with report-protocol-only interfaces (parse
the HID report descriptor), non-US layouts for menu text, keyboard LEDs.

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
