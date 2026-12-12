# H01 badge firmware architecture (decrypted app image) — 2026-09-29

*agent_b. Recon on the decrypted H01 firmware, per the operator's ask ("I wanna know the architecture").
Source image: `firmware/decrypted/update_QX7409_BADGE01_H01_V11.1.0.7_20260514__app_plain.bin`
(1,020,320 B), decrypted from the ZGN-Tec OTA `update_QX7409_BADGE01_H01_V11.1.0.7_20260514.bin`
(serial 1592, QX7409) via `jl-flash-decrypt`. Entropy 7.02 bits/byte (packed image/font/video
resources + pi32 code — decrypted, not the ~7.99 of the encrypted container). Method: format +
categorized-strings analysis (a full pi32v2 decompile is a follow-up; Ghidra needs a pi32 SLEIGH
module). All findings are string/structure evidence unless marked otherwise.*

## Headline
The H01 is **not** a display-only badge like the e87 — it is a **full JieLi dual-mode
Bluetooth audio+video SoC** with a display bolted on. That makes it far richer than the E92
(pure BLE + display), and means the e87 prebuilt CFW is a poor fit for it (would strip audio /
BR-EDR / video). Its value is its **stock** feature set: video, audio, calls, on a 360×360 screen.

## SoC + platform
- **JieLi BR35 / AC707N** family, board **QX7409** (sibling to the e87's QX7413/QX7613). Confirms
  the USB `BR35 UDISK 1.00` enumeration. Core = **pi32v2** (JieLi's proprietary ISA; toolchain
  `jieli-toolchain/pi32v2/clang`). Has **PSRAM** (framebuffer / video decode).
- SDK = JieLi 707-series (`e_badge_707_sdk_200`); build stamp ~`20251215-$1d3e4aa5`, fw V11.1.0.7.
- Debug trace units `DBG_CPU0..3_IF/RD/WR` (trace channels, not 4 app cores — BR-series is a main
  pi32 + a DSP).

## RTOS + task structure (JieLi cooperative RTOS)
`os_task` scheduler with: **BLE_TASK** (BLE stack), **DEV_TASK** (peripheral/device mgmt),
**GUI_TASK** + **DRW_TASK** (UI + framebuffer draw), **RTC_TASK** (clock), **touch_task**,
**pmu_task** (power), **badge_trans_task** (the BLE asset-transfer engine — how images/GIF/AVI get
pushed to the screen), **avi_play_task** (video playback).

## Bluetooth — DUAL-MODE (this is the big surprise vs the e87)
- **BR/EDR (Classic):** `JL_A2DP` (music sink, `a2dp_dec`/`a2dp_tx`), `JL_HFP` (hands-free — the
  `AT+CCLK?` / `CIEV`/`CLIP`/`CCWA`/`CLCC` indicators = phone-call audio + caller ID), `JL_SPP`,
  `JL_REC` (recording), `JL_FTP`. `DBG_BT_BREDR`.
- **BLE:** `DBG_BT_BLE_MPR`, `ble_mult`; RCSP/GATT is the ZRun app control + OTA path (GATT surface
  from the earlier read-only enum: `ae00` + `c2e6fd00`).
- So the H01 can be a BT headset/speaker AND a BLE-controlled display. The E92/e87 is BLE-only.

## Display + media
- **Panel: ST77916, 360×360** — SAME driver as the e87 reference (so the panel is not the mismatch
  risk; the SoC feature-set is). Render path: GUI_TASK → DRW_TASK.
- **Media formats: JPG/JPEG, GIF, AVI** (`-tAVIGIFJPGJPEG`, a GIF decoder `*hGiF`/`HGIFP`). Images +
  animated GIF + **AVI video with audio** (avi_play_task + the DAC).
- **UI pages:** `homebadge_page`, `shake_photo_page` (shake-gesture to change photo ⇒ an
  accelerometer is present/used).

## Audio
- `audio_dac`, `Switch_dac`, `pc_spk` / `Vol_Pcspk`, `Spk test` — DAC + speaker. Drives A2DP music,
  HFP call audio, AVI soundtrack, and system tones (`tone_zh/normal.*`).

## Input / sensors / other peripherals
- **Touch** (touch_task), **buttons** (ADKEY), **accelerometer** (implied by `shake_photo_page`),
  **PWM LED** (`pwm_led`, `DBG_LEDC`).
- ⚠ `hr_module` + `PPg` strings are present — almost certainly **SDK-resident but unused on this
  badge SKU** (the JieLi 707 SDK is one codebase shared with HR bracelets/rings; the badge has no
  PPG sensor). Do not read this as "the badge has heart-rate" without hardware confirmation.

## Storage + filesystem
- **NOR flash** with a **FAT** filesystem (FAT16/FAT32) for UI assets: `UI_FAT`, `storage/nor_ui/`,
  `res_nor_mode`, `nor_sdfile`, `fat_nor`; SDFILE abstraction (`SDFILE`, `ext_sdfile`), file cache /
  page-sync (`file_cache`, `file_sync_page`). Images/fonts/video/tones live in the `nor_ui` partition.
- Mounts: `mnt/sdfile/boot/otp_cfg`, `mnt/sdfile/EXT_RESERVED/INORFS`.

## OTA / boot (multi-image)
JieLi multi-image OTA: `LOADER.BIN` (uboot loader) + per-subsystem images `Zble_ota.bin` /
`Zble_app_ota.bin` / `Zedr_ota2.bin` / `Zspp_app_ota.bin` / `Zusb_hid_ota.bin` / `Znor_ota.bin` /
`Znand_ota.bin` / `Zlcflash_ota.bin` / `Zuart_update.bin` / `Zusb_update2.bin`, plus `cfg_tool.bin`,
`com_flash.bin`. Container magic `BC AF 01` (per the firmware catalog README). The uboot-preserving
CFW path rewrites only the CODE/app partition, leaving LOADER.BIN intact (BLE-recoverable).

## Implications for the badge arc
- **The H01 is the wrong target for the e87 prebuilt CFW** — it's a dual-mode audio/video SoC; the
  e87 image is a display-only BLE profile. A clean CFW for the H01 would need its own SDK build
  (707 SDK, QX7409 profile, keep audio/BR-EDR). Higher effort.
- **The H01's leverage is its STOCK stack:** BLE-push JPG/GIF/AVI to a 360×360 screen + audio cues
  (A2DP/tones) — a very capable rich-presence surface with NO flashing. Drive it via the ZRun/RCSP
  protocol (badge_trans path).
- **The E92 stays the clean CFW target** (pure e87: BLE + ST77916 display, no audio), for when
  code-level control is wanted.

## Follow-ups (not done here)
- pi32v2 Ghidra load (needs a pi32 SLEIGH module) for function-level RE of badge_trans / the
  RCSP-OTA handler / the image-render path.
- Map the badge_trans BLE protocol (the stock image/GIF/AVI push) from the app + the e87 CLI, to
  drive the H01 display over stock BLE for SSEED rich-presence.
- Compare the E92 (`QX7413_E87_..._app_plain.bin`) vs H01 images to confirm the e87 is audio-less.
