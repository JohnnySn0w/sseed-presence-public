# H01 CFW progress — 2026-10-02

This is the current H01 handoff record. Earlier port plans and runbook entries
describe historical assumptions; the hardware results below supersede them.
Device: H01/QX7409, JieLi BR35/AC707N, pi32v2, round 360×360 display.

## Teardown and blocked restore path

The operator explicitly made CFW → vanilla a no-go until this device is recovered.
He opened this unit irreversibly and supplied ten teardown photos, now archived
in the H01 inventory. See [teardown recovery evidence](2026-10-02-h01-teardown-recovery.md).
Battery label confirms 3.7 V / 600 mAh; chip reads AC7074A7, touch AXS5106L,
The operator's October 3 direct reading corrects the PCB stamp to
QX740B_V1.2.20251010 and MCU marking to JL C132749ZFA AC7074A7.
The OEM/package identifier remains QX7409. Battery is soldered in;
front glass appears cracked after opening.
USB data/serial pad mapping and battery voltage remain unverified. The operator has
Pico 2 and a multimeter; requested VBAT-to-GND DC voltage before recovery wiring.

## Latest device state: nonresponsive after vanilla OTA transfer

The operator requested restoring vanilla on this badge to examine original power
behavior, then confirmed Update open and ready. At 22:16:43 local time the
native RCSP restore returned E6=0x00 (success) and the updater sent E7 reboot.
The transferred OEM version is H01 V11.1.0.7 (2026-05-14). Normal stock boot,
touch/buttons and power behavior await the operator's hardware confirmation.
v8 is the last verified CFW build; it is no longer the latest installed image.
v9 remains unflashed.

Restore package: `scratch/h01-flash/h01-stock-restore-rcsp.ufw`, SHA256
`8a5f60089d1e00cb277eefb6056a19d4a85cb8e863eb858ae5164fb7fe7a8a88`.
Validation confirmed the original OEM flash image byte-for-byte, chipkey 0x9847,
outer header CRC and unchanged non-loader payloads. Only transport loader
entries ota.bin/v_ota.bin use the SDK-native bundle previously used for CFW OTA.
The eligibility probe accepted; pass 1 staged the loader (E6=0x80), then pass 2
reconnected at 00:00:5E:00:53:8D and completed successfully. Logs:
`scratch/h01-offline-kit/logs/manual-stock-restore-probe.log` and
`scratch/h01-offline-kit/logs/manual-stock-restore-flash.log`.


Post-transfer hardware check: The operator reported a blank screen, including after
a short Power press and connecting USB. A subsequent 12-second laptop BLE scan
saw 17 nearby devices but no matching H01 application/loader address or name.
Boot is therefore NOT verified despite transport success. Requested unplugged
10-second Power hold/release then USB reconnect, based on the stock
RESET=PB07_08_0 configuration; the operator subsequently reported nonresponsiveness. Do not treat this restore as a
verified recovery procedure or flash another candidate until state is resolved.


Further checks: The operator reported no response to an unplugged 2–3-second Power
hold/release or reconnecting a known-data USB cable (no screen/connection sound).
A 20-second BLE scan saw 16 nearby devices, none matching the known app/loader
MAC or H01 name/services; full scan is saved at
`scratch/h01-offline-kit/logs/post-stock-blank-ble-scan.json`.
Read-only Windows USB PnP inspection found no matching JieLi/BR35 device or
unknown USB device. No further firmware writes were attempted. Current status:
boot failure/unreachable device, cause unresolved. Hardware download-mode entry
needs assessment; asked which JieLi/RP2040 recovery hardware is on hand.
Neither preserved OEM uboot nor E6=00 establishes a working recovery channel.

This establishes a successful CFW-to-OEM OTA transfer and reboot request;
it does not establish wired recovery. Historical installed-state statements
below describe their earlier milestones.

## OEM power scoping follow-up

The operator requested inspecting how original firmware handles sleep/power. See
[stock power scope](2026-10-02-h01-stock-power-scope.md): stock's live power
initialization reads mode 2, stock and SDK P11 images differ, and the existing
manual records a 10-minute auto screen-off option. Power-button hold timing and
soft-off wake are not established. v9 remains unflashed and v8 installed.

## Latest continuation: v9 ordinary CPU sleep candidate (not flashed)

The operator authorized the next CPU low-power stage. The SDK distinguishes config 0
(LOWPOWER_CLOSE), 1 (SLEEP_EN) and 2 (DEEP_SLEEP_EN). The inherited SDK notes prior
E87/DG01 boot hangs with config 2, and a separate combined DCDC/deep-sleep attempt.
No supported runtime mode-switch API was found in the public headers. v9 enables
config 1 only for H01 menu builds and registers an H01 low-power idle target.
Config 2, regulator/oscillator/voltage settings, soft-off and power-on are unchanged.
The runtime veto guards sleep eligibility; it cannot prove power initialization
will be safe on H01. This remains an unflashed hardware test candidate.

The H01 target starts with sleep vetoed. Only after the panel has been suspended
for at least three seconds can it permit ordinary CPU sleep. Held keys, USB,
BLE intent, active OTA, warnings or charging veto it. The gate is cleared before
panel wake/reinitialization and remains cleared throughout normal UI/Update use.
The SDK's other low-power targets and Bluetooth eligibility checks still apply;
this does not force the CPU to sleep. The existing PB7 falling-edge wake callback
and ADC scanning remain intact. Key/USB wake and Update guards remain from v8.

H01 board sleep callbacks now increment volatile entry/exit counters instead of
printing UART characters from the interrupt-disabled power callback. Settings
shows these counts below ADC/key/wake. Compare before and after a 10-second sleep;
increasing counters provide evidence that the power callbacks ran. Functional
wake, actual CPU sleep residency and current savings still need verification.

Clean build and native loader CRC / flash-image preservation checks passed.
App 995744 bytes; 24576 bytes code-slot headroom. Native SHA256:
`7501da9978cfe52ea242e3f27d24a4c2b8d606bbb1db816743e119f3bef23c57`.
The operator answered Not ready yet to the v9 readiness question. No device probe or
v9 transfer was attempted. Offline updater selects v9; v7 and v8 images and
frozen restore runners are retained. `RESTORE-VERIFIED-V8.cmd` requires an
accessible Update screen and a passing probe; it cannot recover an unreachable
badge. Last installed firmware remains v8.

Next: once ready, probe then flash v9; verify boot and Update first; record initial
Settings counters; manually sleep for >=10s, wake, record counters; repeat with
both buttons; verify touch/Back/brightness and idle timeout. Do not call CPU sleep
hardware-verified solely because the build passes or the panel goes dark.

## Latest continuation: v8 panel power-down

The operator accepted panel power-down as the next stage and readied Update for v8.
The v7 manual/idle/wake behavior and OTA/charging guards remain unchanged. v8
calls `lcd_sleep_ctrl(1)` after gating touch and turning off the backlight.
The compiled LCD_POWER_DOWN_EN / TP_POWER_DOWN_EN paths request LCD/touch power
down; on wake it calls `lcd_sleep_ctrl(0)`, waits for LCD reinitialization, resumes
touch through the board task, restores brightness and invalidates the screen.

The SDK routine also releases/reacquires the UI clock lock and manages its frame
buffer on sleep/wake. CPU low-power selection, LDO/DCDC and soft power-off are
unchanged. This is a panel power-down test, not CPU deep sleep or power-off.
The inherited UI warns that another badge's soft-off did not boot via its button;
H01 soft-off/power-on has not been tested. Do not infer a verified recovery path.

Clean build and native loader CRC / flash-image preservation checks passed.
App 994976 bytes; 25344 bytes code-slot headroom. Native SHA256:
`e2338d61c7cfb51928acdd1a6cabfdbb47218ef354c7aa705f8b3d6ab6d2ced8`.
Eligibility accepted. Two-stage native OTA completed at 21:23:27 local time
with final E6=0x00 and E7 reboot. The operator subsequently reported that v8
panel sleep/wake seems to work in response to the requested repeated-cycle,
display, brightness, touch and Back checks. No cycle count or current measurement
was supplied; this is user-reported functional confirmation.
Log: `scratch/h01-offline-kit/logs/manual-panel-sleep-v8.log`.

The offline kit retains v7 firmware and a matching frozen runner, exposed as
`RESTORE-VERIFIED-V7.cmd`. This requires reaching Update mode and passing its
eligibility probe; it cannot recover an unreachable badge. It selects the exact
previously working v7 native image and still requires the typed flash prompt.
No rollback was performed.

Validation needed: repeated manual sleep/wake with each button; display redraw,
brightness, touch and Back after wake; idle sleep; Update staying awake. Actual
sleep current and USB insertion wake remain unmeasured/unverified.

## Latest continuation: v7 screen sleep / wake

The operator requested resuming screen-sleep work and readied the badge for v7.
This supersedes the earlier deferral for this sleep/wake scope. v7 implements:
- Home and Settings auto-sleep after 30 seconds without a held key or touch.
- Hold Power >=2 seconds of recognized press, then release, to sleep from those
  screens. Short-next and 600 ms hold-select remain below that threshold.
- Either physical button wakes; its full press/release is consumed so it does
  not select an item or go Back. Current screen and selected brightness survive.
- Backlight goes to 0, touch sampling is gated off, and the UI skips LVGL work
  while polling keys at approximately 30 ms. Wake resumes touch through the
  existing board task and restores brightness, then invalidates the screen.
- Update screen/active OTA, warnings, charging and USB-online states are excluded
  from sleep. USB insertion or OTA-active state wakes the idle screen. Existing
  charge-screen behavior is unchanged.

This is screen idle, not CPU deep sleep: LCD/touch rails stay powered; CPU
low-power, DCDC/LDO, clock locks and Bluetooth configuration are unchanged.
Actual current savings are unmeasured. Panel power-down and CPU sleep remain
future stages after reliable repeated wake is verified on H01.

The build helper now unwinds the patch stack in reverse order before applying
it forward, because later patches modify earlier context and defeat independent
already-applied checks. A clean SDK compile and native loader CRC / flash-image
preservation checks passed. App 994944 bytes, 25376 bytes code-slot headroom.
Native SHA256: `dd1dca6c2649c235a452dc93dd7f1d46d2eeb607f4422ce3048c2fe080ab4f03`.
Eligibility accepted. Two-stage native OTA completed at 21:10:39 local time
with final E6=0x00 and E7 reboot. The operator subsequently confirmed the requested
sleep/wake checks all work: manual Power-hold sleep, either-button wake with
screen/brightness preserved, touch and Back after wake, and 30-second idle sleep.
He also confirmed the described Update-stays-awake behavior. USB insertion wake
and actual current draw have not been separately measured or confirmed.
Log: `scratch/h01-offline-kit/logs/manual-screen-sleep-v7.log`.

Hardware validation: repeat manual sleep/wake using each button; check that wake
keeps the screen/brightness and consumes the press; confirm touch and Back still
work; wait 30 seconds untouched on Home/Settings; leave Update open longer than
30 seconds and confirm it stays awake. USB wake is a separate unverified check.

## Latest continuation: v6 home and measured Back button

The operator authorized removing/replacing the BLE tool buttons. H01 home now contains
Settings and Update only; legacy tool screens are not exposed there. Other boards
retain their existing menus. The two 260x56 buttons fit within the round panel.

Observed v5 Settings diagnostics (ADC / key / wake):
- Idle: approximately 4095 / 255 / 1.
- Power held: approximately 730 / 11 / 0.
- Back held: 0 / 255 / 0.
- Both held: 0 / 12 / 0.

The inherited driver excluded ADC <=8 from minimum tracking, despite a confirmed
wake-line press. v6 accepts grounded samples only when wake is low, preserves
existing debounce, and explicitly maps the committed <=8 level to KEY_AD_NUM0.
Back emits a request on release, suppressing the power-key classifier, and calls
existing Settings/Update/Mouse exit handlers. The OTA-active exit guard remains.
Back alone and both buttons have identical steady ADC/wake readings, so both
resolve to Back; simultaneous-button discrimination is not implemented.
Power retains short-next / hold-select behavior. No power configuration changed.

Clean build and native loader CRC/image-preservation checks passed. App 994496
bytes, 25824 bytes code-slot headroom. Native SHA256:
`d127ddab47f9d86f96054ebaf88043ef3080b352f9aa10b069b6fc72d7394e7c`.
Eligibility probe accepted. Two-stage native OTA succeeded at 20:59:02 local
time with final E6=0x00 and E7 reboot. The operator subsequently confirmed that
the physical Back button works on v6. He did not provide a new numeric ADC/key
reading; touch rotation and other input behavior remain separately unconfirmed.
Log: `scratch/h01-offline-kit/logs/manual-home-back-v6.log`.

## Latest continuation: v5 input/layout revision

The operator authorized continuing touch, layout and key work. V4 combined H01-only
180° touch rotation, smaller main-menu buttons (260×44 at 52-pixel pitch), and
navigation through the confirmed usable power key. V5 additionally exposes the
existing PB7 ADC sample, recognized key and wake-line bit on Settings. No GPIO
enumeration, extra ADC conversions, resistor-window guesses, or power configuration
changes were added. Separate Back wiring remains unresolved until readings are observed.

The working-key fallback classifies presses on release: short moves focus in
menus, a hold selects, and a short press activates Back on single-target screens.
The threshold is 600 ms of recognized press; physical debounce means roughly a
one-second hold then release is easier to use. H01 does not also interpret these
events as E87 lock/suspend actions. Touch Back remains available on the mouse screen.

V5 clean build and native packaging passed: app 997920 bytes, 22400 bytes code-slot
headroom. Wrapped SHA256:
`c12cb880e006a65af66c14ce331f4df018dc768b3b2ac62a594ffd3d734be501`.
Native SHA256:
`86cdb4e68e496427c5ef38af719d828df95733435f61f74507f49ee9c9d3a175`.
Native eligibility accepted. Two-stage OTA completed at 20:42:16 local time:
loader handoff succeeded, final E6=0x00, and E7 reboot was sent.
Log: `scratch/h01-offline-kit/logs/manual-input-keys-v5.log`.
Touch/menu/key behavior still needs on-device confirmation.

USB behavior differs from the intended charging deferral: The operator reports that
plugging USB in switches this unit to a charging/black screen even after opening
Update. No advertising was found during that state, and the connection-only
probe was stopped before transfer. The operator then lowered brightness and reopened
Update; the subsequent native probe authenticated and accepted. The runner now
instructs operators to charge beforehand and keep Update visible, disconnecting
USB and reopening Update if charging steals the screen. Do not claim USB-powered
Update is reliable on this H01. Do not bypass the firmware battery gate.

The operator clarified the earlier warmth was mild, already cooled, and not concerning
to him. Power work remains explicitly deferred.

The v3 snapshot below remains the record of the first successful native update.

## Verified progress

- Repo consolidation was pushed to main as merge `762a6dc`. MoniCard was already
  merged; the remaining Colmi branch commits were incorporated. The corresponding
  local topic branches were removed; remote branches were retained. H01 work is
  on local `codex/h01-flash-prep`, and has not been published to main.
- Clean H01 SDK builds work on the hypervisor the build host with the pi32v2 toolchain. The board
  arm keeps A2DP enabled and restores the 120-second classic discovery window.
  This is configuration/build evidence; classic pairing and audio are untested.
- The operator completed an original-stock test flash, then the initial CFW flash
  using the offline laptop kit. The CFW splash/menu, display and touch work.
  It is the community badge-tools demo, not yet SSEED's presence firmware.
- BLE mouse use worked with the laptop. Initially neither physical button could
  exit the trackpad. v3 adds a visible touch Back button, voltage/SOC readout,
  decoded X/Y, touch state and a cyan position dot.
- Agent-driven native RCSP update to v3 succeeded, including loader handoff,
  firmware transfer/apply and reboot. The operator subsequently confirmed the screen
  works and supplied a photo of the menu. The coordinate mapping still needs fixing.

## Native OTA failure and correction

The original stock-to-CFW launcher selects wrapped v1 and uses OEM Qix/FD02.
Retries from the running CFW encountered connection failures and a link drop at
REQ_UPDATE. Synchronous staging erasure is a possible contributor, not proven.

Native RCSP connected and authenticated. Its first probe rejected with LOW BATTERY;
a later powered probe accepted. A full transfer then failed with `E6=0x9c`.
The SDK defines bit 7 as an error flag and `0x1c` as
`UPDATE_RESULT_LOADER_HEAD_CRC_ERR`. The preserved OEM OTA bundle contains only
`lcflash_ota.bin`; the SDK bundle includes the required `ble_app_ota.bin`.

`cfw/h01-board-profile/prepare_h01_native.py` creates a native transport container
using the matching SDK's `ota.bin` and `v_ota.bin`. It checks chipkey, loader and
container CRCs and proves H01 `flash.bin` is byte-exact against the input candidate:
app, OEM bootloader, config and internal flash geometry are preserved. Only the
OTA auxiliary bundle and outer container offsets/size change.

The corrected package passed eligibility and the manual update:

1. App at `00:00:5E:00:53:8C` authenticated and staged the BLE loader (`E6=0x80`).
2. Client sent `0x0B`; the badge disconnected itself and advertised the loader at
   `00:00:5E:00:53:8D`. Its mandatory-upgrade flag was confirmed.
3. Loader transferred firmware and returned `E6=0x00` at 20:03:45 operator local tz.
   Client sent E7 reboot and exited successfully.

The CLI's percentage uses the highest requested file offset, not the amount of
sequential payload completed. A displayed 97% does not identify the failure stage.
Detailed local log: `scratch/h01-offline-kit/logs/manual-native-loader-v3.log`.

## Hardware findings and next work

| Area | Current evidence | Next step |
| --- | --- | --- |
| Touch | The operator reports both X and Y inverted; affects badge menus too | Add H01-only 180° transform at driver handoff: `x=359-raw_x`, `y=359-raw_y`, with valid-range handling; test menus and mouse |
| Menu | Photo shows Settings button's lower corners clipped by round panel; menu operates | Shorten buttons/tighten spacing so all controls fit inside visible circle |
| Power button | Cycles item focus in Settings; no apparent response elsewhere | Consistent with key 1 → LVGL Next; adapt screen-specific navigation after confirming mapping |
| Back button | No observed response on any screen | Measure actual H01 GPIO/ADC ladder; inherited E87 PB7 thresholds are unverified |
| Mouse exit | v3 includes touch Back; physical exit failed in v1 | Confirm touch Back behavior; keep an exit independent of physical keys |
| Battery gauge | Reported 69% → 57% during mouse use; user expects 600 mAh | Voltage/SOC diagnostics added; calibration remains unresolved |
| Audio/presence | A2DP enabled in build; BLE mouse tested | Classic audio, stock media compatibility and SSEED presence renderer remain unverified/unimplemented |

**Touch rotation, menu resizing and physical-key fixes are identified work, not
implemented or flashed corrections.** The current flashed app is v3 diagnostics.

Power consumption is **explicitly deferred at the operator's request**. He reports
unusual warmth while idle on battery, near the top/suspected battery area.
CFW has CPU sleep disabled, LDO power mode, full default backlight and continuous
UI polling; these are plausible contributors, not a measured diagnosis. No
temperature or current was measured. Do not silently resume power work or claim
it fixed. No battery capacity/charge limits/cutoffs or low-power settings were changed.
The active SOC estimator is voltage-based; its 200 mAh constant belongs to the
inactive current-integration estimator, so changing it to 600 mAh would not fix SOC.

## Reproducibility and local artifacts

Harness commit: `d1204a478e2a80a5c9fbce85eaca264e7b2cc468`.
SDK commit: `d0167685d032d745d88fe50233302edd46941622`.
Build seat: the build host `/root/jieli-ble-badge-research`, toolchain `/opt/jieli/pi32v2`.
Helpers and patches: `cfw/h01-board-profile/`; build helper forces a clean build.
Local candidate files and manifests: ignored `scratch/h01-flash/`.

| Artifact | Size / SHA256 |
| --- | --- |
| v3 app.bin | 997728 bytes; `0346a0110c386033faf5b98ee51b2ffda35e9a77b8a9f84ab219be61787a63c1` |
| Original v3 wrapped package | 1131067 bytes; `d01e7cd986afcab85f3459d9f3050f6b6acb8f6833b11055b9ff6dffe4fdc97f` |
| Successfully flashed v3 native RCSP package | 1312256 bytes; `00dda5e9ba1a5d95c56f361a9e4eaec44f13cf7c4de13c710917da08010f8c97` |
| Pinned original H01 OEM package | `c5c05d654d524364ddb8dcd2fd591f19a0eee8a7e911c648145ed68df8e4c506` |

Code slot is 1020320 bytes; v3 has 22592 bytes headroom. Corrected native package
was reproduced byte-exactly locally. The offline kit uses installed Python 3.10
and pinned local BLE libraries; it needs no Wi-Fi/SSH/Codex during transfer.
CFW entry points are `PROBE-CFW-UPDATE.cmd` and `UPDATE-CFW-H01.cmd`, with the
Update/Actualizar screen open and USB power connected. Runner validates hashes,
probes first and requires `FLASH CFW H01` before transfer.

A stock native-restore package using the SDK loaders was prepared locally:
`scratch/h01-flash/h01-stock-restore-rcsp.ufw`, SHA256
`8a5f60089d1e00cb277eefb6056a19d4a85cb8e863eb858ae5164fb7fe7a8a88`.
It preserves the entire original OEM flash image. **It has not been flashed,
nor wired into the old restore launcher.** Custom-to-OEM rollback, wired recovery
and a complete unit flash dump remain unverified. Preserving uboot is useful
evidence, not a guarantee that a failed app can recover through BLE.
