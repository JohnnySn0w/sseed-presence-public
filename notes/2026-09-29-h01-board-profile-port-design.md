# H01/QX7409 board-profile port design (2026-09-29)

Agent_b (acct_research), for the operator. Turns the CFW plan's §Part 3-5
(`2026-09-29-h01-cfw-plan.md`) into a concrete, per-file port design, with the board-profile
mechanism nailed down from a full read of the ElectronicCats/jieli-ble-badge-research harness.
Written while the E87 smoke-test build runs on the hypervisor the build host, so the port can start the moment the
toolchain is proven.

## What I confirmed about how a board profile works

The harness supports two boards today (E87, DG01). Adding H01 is a third profile. A profile
lives in three layers, and the surprise is how thin two of them are:

**Layer 1, the build wrapper (`scripts/build-badge-fw.sh`).** A `case "${BOARD}"` sets the
default chipkey, the OTA output stem, and the OTA-packaging path. E87 packs by splicing the
fresh `app.bin` into an OEM-geometry base with `swap_app.py` (OEM uboot preserved, Qix FD00
OTA). DG01 takes a different path (native `.ufw`, re-keyed, area-table graft, geometry check,
RCSP OTA). The H01 arm mirrors E87, not DG01: same AC707N, same OEM-uboot-preserving app-only
Qix path.

**Layer 2, the SDK board knob.** `--board` sets `BOARD=` on the make line, which defines
`CONFIG_BADGE_BOARD_E87` or `CONFIG_BADGE_BOARD_DG01`. That define does exactly one thing: it
flips `TCFG_LCD_SPI_ST77916_ENABLE` vs `TCFG_LCD_SPI_BADGE2_ENABLE` in
`board_ac707n_demo_cfg.h`. Every other board difference (touch controller and pins, ADKEY
thresholds, screen geometry) is already gated on `TCFG_LCD_SPI_BADGE2_ENABLE` in
`board_ac707n_demo.c`, `board/adkey_config.c`, `ui/lcd/lcd_conf.h`. One knob carries the whole
board. The board switch is not tracked as a make dependency, so the wrapper stamps
`SDK/cpu/br35/tools/.badge-board` and forces `make clean` on a change.

**Layer 3, the OTA base image.** `swap_app.py` needs an OEM-geometry base `.ufw` that already
carries the target unit's OEM uboot, flash geometry and Qix wrapper. E87 uses the checked-in
`firmware/custom-fw-ac707n.ufw`. The H01 cannot reuse it: different unit, different OEM image.
This is why the dump-first rule is a hard prerequisite, not just a safety nicety (see below).

## The H01 delta, split by difficulty

The panel is the easy news. H01 uses the ST77916 (from the firmware RE), the same panel family
as E87. So the H01 board knob selects the E87 panel path, not a new panel driver. Chipkey is
0x9847, the same as E87 (confirmed by our firmware pull). So layers 1 and 2 are close to an
E87 clone.

The hard, novel part is Layer 4, which the E87/DG01 profiles do not exercise at all:

**Layer 4, the audio / BR-EDR / A2DP config.** CORRECTED 2026-09-29 after reading the
checked-out SDK on the build host (see "SDK config confirmed" below). My earlier assumption (that the
display-only build strips the whole BR/EDR stack) was wrong, and the truth is much better for
us: BR/EDR classic is already enabled and linked (`TCFG_USER_BT_CLASSIC_ENABLE 1`). The
badge-menu patch deliberately (a) sets `TCFG_BT_SUPPORT_A2DP 1 -> 0` and (b) under
`CONFIG_BADGE_MENU` sets `TCFG_DUAL_CONN_INQUIRY_SCAN_TIME 0` so the badge is NOT discoverable
over classic (phones fall back to the BLE HID mouse). So the H01 audio delta is not "re-add
the stack", it is "flip A2DP back on and restore classic discoverability", a handful of config
lines the stack is already compiled for. Code-size risk is correspondingly much lower.

## Concrete port steps (in order, each gated on the previous)

1. **Smoke build passes (E87 default).** In flight on the build host now. Proves toolchain + SDK +
   patch compile. Nothing H01-specific yet. Gate for everything below.

2. **Get the SDK submodule readable for config work.** After the smoke build, the vanilla SDK
   is checked out at `tools/community-re/jieli-sdks/e_badge_707_sdk_200` on the build host. Read (do not
   yet edit): `board_ac707n_demo_cfg.h`, `board_ac707n_demo.c`, the app config that gates
   BT-classic/A2DP/media (look under `apps/watch/.../app_config.h` and the board cfg). Confirm
   which defines currently strip audio. This closes the Layer-4 unknowns.

3. **Dump the H01 unit (HARD PREREQUISITE, the operator-gated hardware op).** CANONICAL method:
   `2026-09-21-badge-hacking-runbook.md` §Phase 3 (consult it, do NOT re-derive). In brief: H01
   sits in UDISK mode (USB `VID_3654&PID_4B55`); the operator's forced-update handshake = JieLi's
   official Forced Download Tool, a paid hardware dongle sending the USB_KEY (see the runbook's START HERE) (a
   dongle/Pi Pico USB_KEY 0x16EF is the alternative + the brick-recovery path); then
   `jl-uboot-tool "read 0 0x400000 oem-dump.bin"` reads the 4 MB, but only once in UBOOT (it
   can't flip UDISK to UBOOT itself). Mandatory before any custom flash: (a) the swap_app.py OTA
   base must be the H01's own OEM image (Layer 3); (b) the byte-exact dump is the only
   brick-recovery source. No generic OEM image substitutes. Do NOT run `qix dump --auth` first
   (sets TEST_MODE, silently rejects REQ_UPDATE until power-cycle).

4. **Build the H01 OEM-base `.ufw`** from the dump (the equivalent of the checked-in
   `custom-fw-ac707n.ufw`, but for H01). This is the swap_app.py base.

5. **Author the H01 board profile:**
   - `build-badge-fw.sh`: add `h01)` arm (chipkey 9847, OTA stem `custom-fw-h01`, E87-style
     swap_app path pointing at the H01 OEM base).
   - SDK: add `CONFIG_BADGE_BOARD_H01`, wire it to select ST77916 + the H01 touch/buttons.
   - SDK app config: the Layer-4 audio/BR-EDR/video retain + the feature strip.

6. **Reproduce a stock-equivalent H01 build** (audio + BR-EDR + video + display kept), confirm
   it fits the CODE slot.

7. **Flash over BLE from the laptop** (Qix `qix flash <MAC> <img> --oem`), verify boot,
   display, and voice-out survive. Recovery path validated against the dump before this step.

## Open questions to resolve on-target (cannot settle from the harness clone alone)

- **H01 touch controller + pins + buttons.** E87 = AXS5106L on PB1/PB2 + 2 ADKEY; DG01 =
  CST816D on PA5/PA6 + 1 button. H01 unknown. Determine from the stock firmware RE (the GPU box) or
  a UART probe print. Drives the Layer-2 gating for the H01 arm.
- **H01 USB PID.** E87 = 1558. A different PID needs a different chipkey + `isd_config.ini`.
  Our chipkey already matches 0x9847, which is a strong signal the family matches, but verify
  the PID from the dump before flashing.
- **Current audio-strip defines** in the vanilla app config (step 2). Confirms the exact
  Layer-4 edits.
- **Code-size headroom** after adding BT-classic + A2DP + media to the ~973 KB E87 app. Decides
  how aggressive the feature strip must be.

## Why this is tractable

Two of the three classic layers are near-clones of the mature E87 profile (same panel, same
chipkey, same OEM-uboot-preserving Qix OTA). The novel work is confined to Layer 4 (audio/
BR-EDR/video retention) plus the H01 dump/OEM-base, and both are well-scoped. The brick risk is
bounded by the same OEM-uboot-preserving app-only OTA the E87 uses, with the H01's own dump as
the recovery floor.

Tickets: T-4312 (image index-select), T-4327 (audio streaming, unblocked by the Layer-4 A2DP
re-enable). Hardware FLASH stays a the operator-authorized gate.

## SDK config confirmed (2026-09-29, from the checked-out SDK on the build host)

The E87 smoke build is green (`app.bin` 989440 B, OTA `.ufw` 1079363 B, full pipeline proven
on the build host). With the SDK checked out I read the real config. Key files:
`apps/watch/board/br35/sdk_config.h` (board BT config, authoritative), `app_config.h`,
`board_ac707n_demo_cfg.h` (panel selector), `macro_default.h` (defaults).

Confirmed values in the E87 badge-menu build:
- **Panel selector works exactly as documented.** `board_ac707n_demo_cfg.h`: E87 default =
  `TCFG_LCD_SPI_ST77916_ENABLE 1` + AXS5106L; `CONFIG_BADGE_BOARD_DG01` = BADGE2 + CST816D. The
  H01 uses ST77916, so an `h01` board arm selects the E87 panel path. Confirms Layer 2 is an
  E87 clone for the panel.
- **BR/EDR classic: ON** (`TCFG_USER_BT_CLASSIC_ENABLE 1`). Stack initialized. Under
  `CONFIG_BADGE_MENU`, `TCFG_DUAL_CONN_INQUIRY_SCAN_TIME 0` makes it non-discoverable over
  classic (deliberate: forces phones onto the BLE HID mouse; the classic stack stays up, no
  crash). Separate BLE/classic addresses (`bt_make_ble_address`) so classic-off does not kill
  BLE.
- **A2DP: OFF, and turned off BY THE PATCH.** Vanilla SDK shipped `TCFG_BT_SUPPORT_A2DP 1`; the
  badge-menu patch changes it to 0 (patch line 25447). Also off: HFP, AVRCP/AVCTP, SPP, AAC.
  On: HID (for the BLE mouse), MSBC.
- `CONFIG_BT_MODE 1`, `TCFG_USER_BLE_ENABLE 1`.

**This explains the stock A2DP dead-end.** The `H01_Audio CanPair=False` wall we hit is the
same design: the firmware keeps the classic stack up but gates classic connectivity so the
device is not bondable as an audio sink. It is a deliberate config choice, not a hardware or
timing limit. Our CFW controls that choice.

**Re-scoped H01 audio path (T-4327), cheapest first:**
1. `TCFG_BT_SUPPORT_A2DP 0 -> 1` (revert the patch's one-line disable).
2. Restore classic discoverability/bonding for the h01 board (`TCFG_DUAL_CONN_INQUIRY_SCAN_TIME`
   non-zero under the h01 arm, keep the E87's mouse-mode default for e87), enable AVRCP if we
   want transport control.
3. Or, cleanest for our BLE-driven control and avoiding the pairing UX entirely: a custom
   PCM-to-DAC stream over the existing BLE channel (write PCM frames straight to audio_dac),
   which is what already carries our proven AVI voice-out.
**MEASURED on the build host (2026-09-29), not inferred.** Flipping `TCFG_BT_SUPPORT_A2DP 0 -> 1` and
rebuilding clean: compiles + links with zero errors, and app.bin grows only +7680 bytes
(989440 -> 997120). So A2DP is genuinely cheap in code and the BR/EDR infrastructure was
already linked. BUT swap_app.py into the E87 OEM base then reports the image is 1504 bytes
(0.2%) OVER the E87 code slot (so the E87 display-only OEM slot is ~995616 B, and the stock
app.bin fit it with ~6 KB margin). Consequence: on the E87 geometry, A2DP-on needs a ~1.5 KB
trim (one LVGL demo, or move an embedded asset to raw flash). For the H01, the real target,
the OEM code slot is set by the H01's own OEM image (from its dump) and, being a dual-mode
audio device, is plausibly larger, so the overflow may not apply at all. The dump settles it.
Net: the feature strip is a small, precise lever (~1.5 KB on E87 geometry, possibly zero on
H01), not the large code-size fight first feared.

**Still to resolve on-target:** the H01's own OEM-base `.ufw` (dump-first, the operator-gated), the
H01 USB PID vs E87's 1558, and whether the h01 board needs a different touch controller (likely
irrelevant for our BLE-driven feature set). The board arm (Layer 1-2) plus the A2DP re-enable
(Layer 4) can be authored against the checked-out SDK now; flashing waits on the dump + gate.
