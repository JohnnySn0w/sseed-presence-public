# H01 stock power-management scope — 2026-10-02

## Findings

The exact stock H01 firmware contains a power parameter block with the SDK's
DEEP_SLEEP_EN value (2). Stock initialization reads its config field. This is
strong static evidence for OEM deep-sleep configuration; it does not establish
sleep residency/current or prove our SDK app can safely use the same mode.

The CFW image preserves stock P11 companion-controller firmware, whereas the
SDK ships a different P11 image. Power/IPC compatibility must be assessed before
making the CFW equivalent to OEM sleep. v9 remains an ordinary-sleep candidate,
not flashed. The static analysis below performed no device writes. Subsequently, vanilla was restored by native OTA at the operator's request; see the progress record for transfer evidence and pending stock behavior checks.

## Exact image and parameter evidence

- OEM: `firmware/update_QX7409_BADGE01_H01_V11.1.0.7_20260514.bin`.
  SHA256 `c5c05d654d524364ddb8dcd2fd591f19a0eee8a7e911c648145ed68df8e4c506`.
- Extracted app matches the committed plaintext byte-for-byte: 1020320 bytes,
  SHA256 `ca918d559fe0790d7e3a8e4859d422f157f9e4d33ce40de6492158ec0eaa5378`.
- Unique power-parameter-shaped block at app offset `0xf5758`:
  `00366e0100000000000000000000000000000000000000000b05020000000000`.
- Symbol-identified v9 SDK `power_param` at RAM `0x122bb4`:
  `00366e0100000000000000000000000000000000000000000b05010000000000`.
  The only difference in these 32-byte blocks is the config byte, offset 26:
  stock 2, CFW 1. Fields include 24 MHz clock, voltage enum bytes 11/5 and
  oscillator enum 0; no stock regulator mode is established by this block.
- SDK `interface/driver/cpu/br35/asm/power/power_api.h` defines config 0 =
  LOWPOWER_CLOSE, 1 = SLEEP_EN, 2 = DEEP_SLEEP_EN.
- Stock bytes at app `0xf5750` point to candidate RAM `power_param=0x107158`,
  followed by a null wakeup-parameter pointer. The corresponding `power_pdata`
  RAM location is `0x107150`.
- Stock pi32 toolchain disassembly at `0x0c06cef0` loads `r8=0x107150`, reads
  `[r8+0]` then `b[r0+26]`, and stores that mode into driver state at
  `0x1054a8+93`. It subsequently branches based on mode 2 (`0x0c06cf38`), and
  tests the saved mode before calling more initialization (`0x0c06cf96`).
  This ties the candidate data to executable power initialization rather than
  merely an unused string or GUI resource.

## Address mapping caveat

For this scope, the stock raw app was wrapped in a synthetic ELF32-pi32v2 .text
section at `0x0c000100` and decoded by `/opt/jieli/pi32v2/bin/objdump` on the build host.
This is an analysis wrapper, never a flashable image. The mapping resolves actual
instruction immediates to stock strings: e.g. `power_on_page` at app `0xe8986`
is loaded as `0x0c0e8a86` at `0x0c00b4be`. Instructions and RAM-pointer loads are
coherent under that mapping. App contents also include RAM initialization data;
not every byte is executable code or mapped as XIP at runtime.

The earlier 2026-09-30 SLEIGH note calls `0x19b34` a proven single load base.
Do not use that as the XIP code base for this power trace. Its string-pointer
score and reset-vector stack initialization do not independently establish a
single executable mapping. Reconcile that Ghidra project before interpreting
its absolute calls. The SDK toolchain decoder is available now and was used here.

## P11 comparison

| Source | P11 bytes | SHA256 |
|---|---:|---|
| Exact H01 OEM | 10536 | `e23867e2e411bb8713cb5e698ba4bdbcd63f062e9c0381ccba6b122d5f222fed` |
| Packaged CFW v9 | 10536 | `e23867e2e411bb8713cb5e698ba4bdbcd63f062e9c0381ccba6b122d5f222fed` |
| SDK native package used for loader sourcing | 10380 | `b7cb5effd780d61e8a170190addbcda0df41ceb0caa82a84c8f148a6fb1ed644` |

Different P11 bytes are a compatibility lead, not proof of a bug or an instruction
to replace the OEM controller firmware. Native packaging currently replaces only
OTA loader entries and intentionally preserves the H01 flash image/resources.
Changing P11 needs separate ABI/wakeup investigation and packaging validation.

## Stock controls and metadata

- Existing inventory notes and the photographed H01 manual record automatic
  screen-off after **10 minutes of inactivity**, with an always-on alternative:
  `inventory/ebadge-zrun-h01-30/README.md`, Controls and functions;
  `manual-functions.jpg`, Sleep paragraph. This is UI behavior, not proof of
  CPU deep-sleep residency. The CFW's current 30-second timeout is our choice.
- The stock flash-resident boot config contains `RESET=PB07_08_0`.
  Do not assume this gives a working soft-off wake gesture.
- Stock `config.dat` contains a `power_io` item at data offset `0x150`, length 6,
  value `PC03_1`. The comparable SDK `custom_cfg.c` reads this as update/custom
  metadata and copies it to CFG_ITEM_POWER_IO_ON_OFF. It is not sufficient to
  identify the physically connected H01 power key. Our measured buttons affect
  PB7 ADC/wake; the inherited LCD profile also uses PC03 as LCD reset.
- Stock has `power_on_page`, `power_off_page` and power tones. These confirm UI
  code/resources exist, not the exact shutdown handler or reliable button reboot.
- No H01-specific power-button hold duration was found in the searched repo notes
  or photographed manual panels. SuperBand's approximately three-second Back
  power-on instruction is a different device and must not be applied to H01.

## Next investigation

1. Trace OEM shutdown handlers to actual soft-off and P33 wake setup, including
   key gating/hold timing and any regulator changes.
2. Compare OEM P11/host IPC and sleep initialization with the current SDK;
   establish whether retaining OEM P11 is compatible with CPU sleep.
3. Reconcile the older Ghidra memory mapping with XIP/RAM regions for accurate
   cross-references and decompilation.
4. Use stock behavior as the reference, keeping known-working v8 until the next
   candidate is ready. Build success and config=2 alone are not a power-off/on
   validation or evidence of measured current savings.

Analysis extracts live in ignored `scratch/h01-flash/h01-stock-*`; SDK symbols
in `h01-sdk-v9.elf`; synthetic wrapper in `h01-stock-analysis.elf`. Reproduce
extraction with the harness `parse_ufw`, compare app hashes, inspect SDK ELF symbol
`power_param`, and decode stock ranges `0x0c06cef0..0x0c06cfa8` and
`0x0c00b3d2..0x0c00b4cc` with the pi32v2 objdump.
