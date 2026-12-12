# H01/QX7409 board profile

> Note: the sdk-h01-*.patch files this profile applies are not included in this public snapshot.

**Current handoff:** [2026-10-02 H01 CFW progress](../../notes/2026-10-02-h01-cfw-progress.md).
Native v3 boot/display and v5/v6 OTA are confirmed. v6 adds a Settings/Update home
and maps Back from measured ADC/wake readings, retaining touch rotation and
power-key navigation. The operator confirmed physical Back works on v6; other input
validation remains pending. Both buttons together
resolve to Back because their steady ADC level matches Back alone.
The operator requested resuming screen-sleep work. v7 adds 30-second idle sleep and
2-second Power-hold sleep from Home/Settings, with consumed button wake. Update
stays awake. The operator confirmed v7 manual/idle sleep and button wake, including
touch and Back afterward. v8 adds SDK LCD/touch power-down and waits for LCD
reinitialization on wake; the operator reports this works. CPU deep sleep and
soft power-off remain unverified. v9 ordinary CPU sleep is built and packaged,
not probed/flashed: The operator is not ready yet. v9 adds an idle-only sleep veto and
Settings entry/exit counters; config 2/deeper sleep stays disabled. Current savings
remain unmeasured.
The detailed chronology below includes earlier, superseded validation states.

## Current continuation — 2026-10-02

### Latest hardware observations: power and keys

The operator confirms the post-native-update screen works and both touch axes are
inverted; the H01 needs a 180-degree coordinate transform at the touch-driver
handoff. His photo shows the main menu's Settings button clipped by the round
panel. The power button cycles focus in Settings but does nothing apparent on
other screens; this is consistent with KEY_AD_NUM1 -> LV_KEY_NEXT. Back has no
observed response, so KEY_AD_NUM0/pin/ladder mapping remains unresolved.

The operator reports unusual warmth compared with stock. The compiled community
configuration disables CPU low-power sleep (TCFG_LOWPOWER_LOWPOWER_SEL=0), uses
PWR_LDO15 rather than the stock DCDC setting, starts the backlight at 100%, and
polls the UI continuously. These are plausible contributors, not a measured
thermal diagnosis. The upstream patch says enabling its previous sleep/DCDC
combination hung the E87/DG01 at boot; do not enable it blindly on H01. The menu
also lacks a verified power-off gesture, and the undetected Back key blocks its
usual suspend path. The operator clarified that it warms while idle on battery, near
the top/suspected battery area; temperature and current were not measured.
He clarified the warmth was mild and had already cooled. He explicitly deferred power-consumption work. Continue the touch/menu/key work;
no stock rollback was performed, and power changes have not been made.

### On-device results and mouse follow-up

The operator reports successful offline stock and CFW flashes, a working splash/menu,
and successful BLE mouse use with the laptop. In mouse mode neither physical
button returned to the menu. The current firmware assumes the E87's PB7 ADKEY
ladder (raw ADC levels about 279/405/737, thresholds 342/571/1500), bypassing the
OEM's syscfg key configuration. H01 pin/ladder values remain unverified. The
keypad maps key 0 to Enter and key 1 to Next; the mouse Back target is invisible,
so even a correctly mapped second key cannot activate it.

`sdk-h01-ui.patch` adds an H01-only visible touch Back button using the existing
mouse teardown callback, and displays estimated percent plus measured millivolts
once per second during mouse use. Physical-key mappings are retained pending
measurements. The clean-build helper applies both board and UI patches.

Battery reportedly dropped from 69% to 57% during mouse use. The active estimator
uses battery voltage and a configured curve plus persisted state. Its 200 mAh
capacity constant belongs to the inactive current-integration estimator; changing
it to 600 mAh would not change the running gauge. Voltage sag, curve mismatch,
or stale state remain hypotheses. No charge limits, voltage cutoffs, or estimator
settings have been changed. OEM restoration from CFW remains unverified.

The v2 clean build passed on the build host: app 997408 bytes, slot headroom 22912 bytes,
changed-layer CRC checks passed, and OEM uboot preserved. Candidate SHA256:
`36454b86273de4103911e5e93f2e441f70290ec62aca889836477d04a03b552b`.
This follow-up UI has not been exercised on hardware. The operator has not yet checked
whether the physical keys work outside the mouse screen.

The operator also reports Y inversion or wraparound in the badge menus, not only in
the laptop mouse cursor. H01's AXS5106L path passes decoded coordinates through
unchanged; the 180-degree transform in the community code is confined to the
DG01/controller-autodetect path. The active decoder matches the reference
AXS5106L byte layout (12-bit X at bytes 2/3, Y at 4/5 of register 0x01's packet).
LVGL has `LV_USE_LARGE_COORD=1`, so the timer path's int32 coordinate pointers
do not narrow to 16 bits. These checks do not establish H01 orientation or range.
Reference implementation:
https://github.com/dkyazzentwatwa/esp_lcd_touch_axs5106l/blob/main/esp_lcd_touch_axs5106l.cpp

The v3 UI patch extends the mouse screen with cached decoded X/Y, DOWN/UP state,
and a cyan touch-position dot, updated every 100 ms. It reads the existing cache,
adding no I2C reader. The dot is hidden for out-of-range coordinates; the numeric
readout still exposes them. It does not intercept touch events. No axis inversion,
scaling, clipping, or controller-firmware changes are guessed. A slow downward
stroke should distinguish steady reversed Y from discontinuities or out-of-range
values before selecting the board transform. These diagnostics are hardware-unverified.
The corrected v3 clean build passed: app 997728 bytes, headroom 22592 bytes,
changed-layer CRC checks passed, OEM uboot preserved. Candidate SHA256:
`d01e7cd986afcab85f3459d9f3050f6b6acb8f6833b11055b9ff6dffe4fdc97f`.
No device connection or flash was performed while preparing v2/v3.

### CFW update launcher and live native probe

**Subsequent manual native OTA succeeded.** The operator authorized direct work after
his connection stabilized. Initial v3 transfer failed with E6=0x9c at a reported
97%. SDK `interface/update/update_loader_download.h` defines bit 7 as the error
flag and 0x1c as `UPDATE_RESULT_LOADER_HEAD_CRC_ERR`. The OEM-preserved ota.bin
contains only lcflash_ota.bin, while native RCSP needs the SDK BLE app loader.
The displayed percentage is based on the highest requested file offset, not
sequential payload completion; it is not a reliable stage-completion estimate.

`prepare_h01_native.py` replaces only the transport container's ota.bin and
v_ota.bin with the matching SDK entries, validating the SDK chipkey, loader
directory/body/header CRCs, and container CRCs. It recalculates transport offsets
and size, and proves the entire H01 flash.bin image is byte-exact against v3,
including app, OEM uboot, config and internal geometry. Corrected native UFW is
1312256 bytes, SHA256
`00dda5e9ba1a5d95c56f361a9e4eaec44f13cf7c4de13c710917da08010f8c97`.
Local reproduction matched exactly. Example:

```powershell
py -3.10 cfw/h01-board-profile/prepare_h01_native.py --harness scratch/h01-build-harness `
  --candidate scratch/h01-flash/h01-touch-diagnostics-v3.ufw `
  --sdk-ufw scratch/h01-flash/h01-sdk-update.ufw --output PATH/TO/fresh-native.ufw
```

The corrected probe accepted. Manual pass 1 staged the BLE loader (E6=0x80),
performed 0x0B handoff, and reconnected at loader MAC 00:00:5E:00:53:8D with its
mandatory-upgrade flag confirmed. Pass 2 transferred code and returned E6=0x00
at 20:03:45 operator local tz; the client sent E7 reboot and exited successfully.
Detailed log is ignored `scratch/h01-offline-kit/logs/manual-native-loader-v3.log`.
This validates native OTA transfer/apply and loader handoff. Updated UI behavior
and touch calibration still require the operator's observation; OEM rollback is untested.
`Run-H01-CfwUpdate.ps1` and the offline kit now select the corrected native package,
validating its provenance hash. The original wrapped candidate remains separately
preserved for stock Qix use; stripping it alone is insufficient for native RCSP.

The earlier probe and launcher history follows:

The original `FLASH-H01.cmd` selects v1 and uses OEM Qix/FD02. The operator's pasted
retry logs show radio-off, connection timeouts, then link drops at REQ_UPDATE,
before firmware payload transfer. CFW's custom Qix single-bank handler erases
staging synchronously during REQ_UPDATE; this is a possible contributor to the
drop, not a confirmed cause. The OEM launcher is not the new v3 CFW updater.

`Run-H01-CfwUpdate.ps1` now provides Check/Probe/Flash through native RCSP, using
v3 with its 27-byte Qix wrapper stripped. It verifies kit hashes, the wrapper and
exact native payload relation, requires an accepted native probe before Flash,
and asks for `FLASH CFW H01` after reminding the operator to keep USB power on.
The offline kit includes `CHECK-CFW-UPDATE.cmd`, `PROBE-CFW-UPDATE.cmd`, and
`UPDATE-CFW-H01.cmd`. Kit Check passed in Windows PowerShell 5.1.

On the user-confirmed CFW Update screen, native RCSP connected and authenticated
successfully. E2 returned can_update=1 (LOW BATTERY), accepted=false. No firmware
payload was transferred or applied. Keep Update visible with USB power connected
and confirmed charging before retrying the probe. Do not bypass the firmware's
battery gate while diagnosing its percentage estimate. Native transfer/rollback
remain hardware-unverified.

The historical v0 below was compile-validated; the current patch adds an H01-only
exception to the badge menu's classic-discovery disable. H01 now retains the SDK's
120-second inquiry scan window alongside A2DP. This enables discovery in configuration;
pairing and audio playback still require hardware verification. The updated patch applies
and reverses against the vendor SDK's Makefile and sdk_config.h after the community menu
patch, including their mixed line endings. A clean the build host build on 2026-10-02 passed:
app.bin remains 997120 bytes, with 23200 bytes headroom. Candidate UFW SHA256 is
`1430054c799806f47a21ae086345b34d9addbcd1fb3f36ab355006dde91ccac0`.
The laptop reproduced the same package byte-exactly from the downloaded app.bin.
Its live request-header probe passed (state 1, offset 0, response 6.578 seconds),
and the latest battery read returned 53%. No firmware data was sent.

The operator requested a hold because Wi-Fi was dropping. A self-contained laptop kit
is staged in ignored `scratch/h01-offline-kit/`: existing Python 3.10 plus copied
Qix/BLE libraries, the verified candidate, full OEM backup and unwrapped native
RCSP restore file, checksums, logs, and separate Check/Probe/Flash/Restore launchers.
`Run-H01-Offline.ps1` is the tracked runner source. Check mode passed without a
device connection. Flash requires typing `FLASH H01` in the separate local window;
it does not depend on SSH, Wi-Fi, or Codex. Native restore remains unverified on this
H01. No flash was started during kit preparation.

The operator requested an OEM test first. The kit now includes `FLASH-STOCK-H01.cmd`
(`Run-H01-Offline.ps1 -Action StockFlash`), selecting the pinned original H01
V11.1.0.7 OEM image and requiring `FLASH STOCK H01`. This exercises the same
OEM Qix transfer and reboot path before CFW; it does not establish CFW board
compatibility or custom-to-OEM recovery. Verify normal stock boot/display/buttons/BLE
after that test before proceeding. Kit checks passed again; no stock flash was started.

Two local helpers now make the next build reproducible:

```bash
# On the existing Linux seat, with upstream setup-badge-build.sh already completed:
bash /path/to/sseed-presence/cfw/h01-board-profile/build-h01.sh \
  /path/to/jieli-ble-badge-research /path/to/h01-next.ufw
```

`build-h01.sh` applies the board patch, forces a clean H01 build, and invokes
`prepare_h01.py`. `JIELI_ROOT` optionally selects the pi32v2 toolchain (default `/opt/jieli`).
The harness needs `tools/ufw-repack` and `tools/community-re/jl-misctools/firmware/jltech`.
For an existing, provenance-checked H01 app.bin, packaging also works on Windows:

```powershell
py -3.10 cfw/h01-board-profile/prepare_h01.py --harness scratch/h01-build-harness `
  --app PATH/TO/h01_app.bin --output scratch/h01-next.ufw
```

The packager pins the H01 OEM SHA256, checks code-slot fit and the CRC layers it changes,
and checks bootloader, auxiliary payloads, and geometry preservation. It emits a `.json`
manifest alongside the UFW. OEM auxiliary-entry CRC conventions are not reinterpreted;
those payloads remain byte-exact. Packaging checks do not establish working board wiring.
It never connects to Bluetooth or writes device firmware.

Verified locally: OEM unpack/repack is byte-exact; packaging the extracted OEM app
reproduces the original OEM image; a test-only altered app exercises changed CRCs and
bootloader preservation. Test-only artifacts in ignored `scratch/` are not flash candidates.

Live preflight on 2026-10-02: H01 `00:00:5E:00:53:8C` advertised at -52 dBm;
authenticated battery read returned 57%. A subsequent OEM `qix flash --probe-only --oem`
accepted the request header: state 1, offset 0, allow_len 262144, response in 6.672 seconds.
Only the 27-byte request header was sent; no firmware data or apply command was sent.
This tests negotiation, not acceptance or boot of a complete CFW image.

The operator verified the hypervisor's ED25519 host fingerprint through a trusted source:
`SHA256:u2tWns/9PLdXS1iYwnlaFroCg5SzPOkSL8Ad/NcyNSc`. Strict checking against a
task-local known_hosts file passes for `198.51.100.24`. Root login rejects the laptop's
existing keys initially; the operator added the laptop public ED25519 key through the
trusted console, and root access to the build host then succeeded. Build inputs and preserved
previous app are in the build host `/root/sseed-h01-prep-20261002/`; current candidate and
manifest are `h01-discovery-v1.ufw` and `h01-discovery-v1.json` in that directory.
First CFW boot, display, touch and laptop BLE mouse use were subsequently confirmed
by the operator as described above. OEM restoration remains unverified on this H01.

Local preparation used ElectronicCats harness commit
`d1204a478e2a80a5c9fbce85eaca264e7b2cc468`.

## Historical port notes (superseded by the current results above)

Recovery and safety claims in these early notes were provisional. Successful
boot/display/touch does not establish wired recovery or custom-to-OEM rollback.

Agent_b, 2026-09-29. The H01 board profile for our CFW, built on
`ElectronicCats/jieli-ble-badge-research` (which builds the JieLi `e_badge_707_sdk_200` SDK for
the AC707N/BR35 e-badge). Full design + rationale:
`../../notes/2026-09-29-h01-board-profile-port-design.md`.

## What's here

`sdk-h01-board-arm.patch` — the SDK-side board arm. Two small changes:
1. `SDK/Makefile`: `BOARD=h01` maps to `-DCONFIG_BADGE_BOARD_H01`.
2. `SDK/apps/watch/board/br35/sdk_config.h`: `TCFG_BT_SUPPORT_A2DP` is gated on the board flag,
   so H01 keeps A2DP on (dual-mode audio) while E87/DG01 stay display-only.

The panel and touch are inherited automatically: the SDK's panel selector routes any non-DG01
board to the ST77916 + AXS5106L path, and the H01 uses the ST77916, so `BOARD=h01` gets the
right panel/touch with no further change. Chipkey is 0x9847, same as E87.

## Status: flashable image PROVEN (no USB dump), flash is the operator-gated

Built clean on the hypervisor the build host (2026-09-29):
`export PATH=/opt/jieli/pi32v2/bin:$PATH && ulimit -n 65536 && BADGE_CHIPKEY=9847 make MENU=1 BOARD=h01`
produces `app.bin` = 997120 B (vs 989440 B for the display-only E87 build; the +7680 B is the
A2DP profile, which links cleanly).

### Packaging PROVEN with NO USB dump (2026-09-30)

The USB dump is OFF the critical path for trying CFW. We already hold the H01's own OEM image
from the serial-oracle: `../../firmware/update_QX7409_BADGE01_H01_V11.1.0.7_20260514.bin`
(serial 1592, QX7409/H01). It parses as a valid Qix-wrapped OEM UFW (chipkey 0x9847, chip
AC707N, full JLFS geometry, `app.bin` code slot = 1020320 B). `swap_app.py` packs our H01 build
into it cleanly:

```
swap_app.py firmware/update_QX7409_BADGE01_H01_V11.1.0.7_20260514.bin  h01_app.bin  h01_cfw.ufw
#   OTA app slot : 1020320 bytes
#   your app.bin :  997120 bytes  -> fits, 23200 B headroom (97.7% of slot used)
#   -> h01_cfw.ufw (1131067 B), all CRCs recomputed, re-parses clean
```

So the code-slot fit is CONFIRMED on the H01's own geometry (the E87 slot was 1.5 KB short; the
H01 dual-mode slot has 23 KB headroom, as predicted). A flashable H01 CFW `.ufw` builds with
zero USB and nothing from the operator. Persisted at `~/badge-cfw-builds/h01_cfw_v0_a2dp_*.ufw`
(regenerable from the recipe above; not committed, 1.1 MB binary).

**What this first image is, honestly:** the E87 badge-menu app (LVGL menu + BLE tools) with A2DP
compiled on, packed into the H01's own OEM geometry. It proves the build+package+flash pipeline
on the H01 with no USB dependency. NOT yet verified: whether the E87 app code (reference board
`qx7613`) drives the H01's actual board (`QX7409`) correctly for display and audio — that needs a
flash to test. It is uboot-preserving (OEM uboot byte-preserved), so a bad flash is
BLE-recoverable (`qix rcsp-flash` with the OEM image), NOT a hard brick, as long as we never
flash a raw SDK image.

Still to do (all post-first-flash, and none USB-gated):
- **Flash** via `qix flash <MAC> h01_cfw.ufw --oem` from the laptop (BLE). The operator-authorized gate.
- **Board-specific tuning** if the QX7409 display/audio differs from qx7613 (pins/panel init).
- **Classic discoverability / PCM-to-DAC** so A2DP audio actually pairs/streams (T-4327). The
  badge-menu build sets `TCFG_DUAL_CONN_INQUIRY_SCAN_TIME 0` under `CONFIG_BADGE_MENU` to hide
  classic; the h01 arm restores it, or we use PCM-to-DAC-over-BLE (no pairing UX).

The USB dump remains a belt-and-suspenders recovery backup (see Dump path below), not a
prerequisite.

### Flash-risk taxonomy, verified against the H01's own firmware (2026-09-30)

The operator's framing: the risks of running E87-derived code on the H01 are (1)
missing instructions, (2) missing peripherals, (3) drivers not meant for the H01 board. Checked
each against the decrypted H01 OEM app (`../../firmware/decrypted/..._app_plain.bin`):

1. **Missing instructions (ISA): NOT a risk.** Both are JieLi BR35/AC707N, core **pi32v2**. The
   H01's own firmware is built with the same `pi32v2/clang` toolchain as our build (confirmed in
   `../../notes/2026-09-29-h01-firmware-architecture.md` from RE of the H01 image; UFW header
   reports `chip='AC707N'`). Same instruction set, so the code executes.
2. **Missing peripherals: LOW.** The H01 is a SUPERSET of the E87 (dual-mode audio+video, PSRAM,
   speaker vs display-only). Our E87-derived code uses a subset of what the H01 has.
3. **Drivers / board config: the real one, but NARROWED.** The panel is confirmed the SAME
   driver: the H01 app carries the `st77916` string and the arch note concluded "Panel: ST77916,
   360x360 - SAME driver as the e87 reference (so the panel is not the mismatch)." So the panel
   DRIVER is not the risk. What remains: the exact **GPIO pin wiring** of that panel (and touch/
   buttons) on QX7409 vs the config our CFW compiles in. Our build inherits the SDK's community
   demo board (`board_ac707n_demo`), whose SDK-verified LCD pins are `pin_reset=PC03`, `pin_en=PC01`,
   `pin_en_ex=PC02`, `pin_te=PC00`, `pin_bl=IO_LCD_PG`; touch AXS5106L, `TP_INT=PB08`, `TP_RESET=PA02`.
   (Correction to earlier notes that listed "CS=PA07, DC=PA02": this is a hardware-QSPI "push-screen"
   panel with fixed data IO, so there is no separate CS/DC GPIO in the struct; PA02 is the touch reset.)
   If QX7409 wires the LCD control lines differently, the display comes up wrong/blank (recoverable,
   not a brick). Touch is irrelevant to our BLE-driven use.

**Net:** the two big risks (ISA, panel driver) are retired. The residual is the panel's pin wiring,
which is BLE-recoverable if wrong, so a careful flash is low-risk.

### Pin-RE finding (2026-09-30, byte-search, no hardware)

I tried to verify the pins from ground truth before any flash. Resolved the SDK encoding
(`IO_GROUP_NUM=16`, so `PC0x=0x20+x`, `NO_CONFIG_PORT=-1`, `IO_LCD_PG=0xE7`) and the struct layout
(`lcd_drive.h`: five `int` fields, order `reset, en, en_ex, bl, te`), then searched all five OEM
`app_plain.bin` images (4x E87 + the H01) for that struct. **Result: the community demo LCD pin
arrangement does NOT appear as a struct in ANY OEM badge firmware, E87 included.** The PORTC pins
show up only inside a descending GPIO-enum lookup table (`...PC03,PC02,PC01,PC00,PB15...`), not as
a config struct. So the demo pins our CFW inherits are compile-valid and BLE-plausible but are NOT
display-pin-validated against real badge hardware, and this uncertainty applies to E87 as much as
H01 (it is not H01-specific). The real OEM `lcd_spi_data` struct is not locatable by pin-value
byte-search; extracting the true pins needs a pi32v2 disassembly to find it via code xref.

**NEXT (two settling paths, either works):**
- **Precision (no hardware) — SLEIGH now INSTALLED + VERIFIED (T-4414, 2026-09-30):**
  `kagaimiq/ghidra-jieli` pi32v2 is installed in Ghidra 12.1.4 on the GPU box and disassembles the H01
  app correctly (ISA confirmed pi32v2; load base `0x00019b34`, derived empirically + confirmed by the
  `mov sp,#0x100e00` reset vector at byte 0). Saved project `~/badge-fw-re/h01proj.rep`, decrypted app
  `~/badge-fw-re/decrypted/H01_app_plain_canonical.bin`. Full write-up: `../../notes/2026-09-30-h01-pi32v2-sleigh-install-verify.md`.
  Remaining for pins: load the project, find the `lcd_spi_data` xref / LCD-QSPI init, read the GPIO
  immediates, then diff and align the h01 arm. Caveat: pi32v2 SLEIGH is early-stage, so expect local
  decode gaps at undefined opcodes and fill by hand where the LCD-init function lands on one.
- **Empirical:** the (the operator-gated) first flash IS the display test. Blank/garbled screen =
  pin mismatch, then go to the SLEIGH path; a clean display = the demo pins happen to match. Either
  way BLE-recoverable, so iteration is safe. This matches the operator's "stop waiting, try the CFW."

## Dump path (for the flash step)

**CANONICAL record: `../../notes/2026-09-21-badge-hacking-runbook.md` §Phase 3** (worked out
2026-09-21 with the operator's own hardware observations). Do NOT re-derive this from generic tool
docs; consult that runbook. Summary so this file is self-contained:

- The H01 sits in **UDISK** (normal mass-storage) mode: USB `VID_3654&PID_4B55`, "BR35 UDISK"
  (drive D:), confirming the AC707N/BR35 family. That is NOT UBOOT/download mode.
- **Getting into UBOOT/download mode** (a plain cable ALONE will not do it): (a) **JieLi's
  official "Forced Download Tool"** (强制升级/download tool) soft-reboots UDISK into download
  mode over the plain USB cable — this is the operator's "forced update handshake", the plain-cable
  path; (b) a **dongle / Pi Pico** (`pi-pico-jl-dongle`) sends the USB_KEY `0x16EF` on the raw
  lines — the alternative, and the only path on a bricked/blank chip (cold recovery); (c) a
  failed boot auto-enters download mode.
- **`jl-uboot-tool` reads the 4 MB** (`read 0 0x400000 oem-dump.bin`) **only once the chip is
  already in UBOOT** — it cannot flip a running UDISK device into UBOOT itself. BR35 UBOOT1.00,
  protocol v2, `memory-rw-mengli-crypt` quirk handled; it loads its BR35 loader for the read.
- Do NOT run `qix dump --auth` before flashing (sets TEST_MODE, silent REQ_UPDATE reject until a
  power-cycle). The dump is read-only/safe; UBOOT entry is a reversible reboot-to-bootloader.

## Eventual home

This lives as a draft here; the real home is a fork of `jieli-ble-badge-research` where the
board arm folds into the SDK patch and `build-badge-fw.sh` gains the `h01)` case.
The local helper above uses the already verified H01 OEM geometry; a USB dump is no longer
the packaging prerequisite described in the older port-design notes.
