# sseed-presence PoC on the Waveshare ESP32-S3 AMOLED: decision + bring-up plan

Date: 2026-10-04
Author: agent_b (acct_research)
Follows: notes/2026-10-04-presence-hardware-platform-scan.md

## Decision (the operator, 2026-10-04)

Proximity/distance ranging is a nice-to-have, not necessary right now. So BLE 6 Channel Sounding (Nordic nRF54L15) is parked as a future option, and the PoC surface is the Waveshare ESP32-S3-Touch-AMOLED-1.75C: best-in-class display and audio on an open SDK, which collapses the JieLi badge CFW arc. Acquiring the board is the one gating step, and it is the operator's purchase call. Everything below is prep that can land before the board arrives and be validated on it immediately.

## PoC target (unchanged)

A physical rich-presence surface for a bridge persona: fast rich emote display and a synthesized voice out of a speaker, PoC-grade. On this board, voice-IN also becomes possible for the first time (the badge had no mic), so the stretch goal is a two-way bridge.

## Platform stack

- SDK: ESP-IDF (with LVGL for the UI). Everything here is open and documented, no reverse engineering.
- Display: CO5300 AMOLED, 466x466 round, over QSPI, driven through LVGL.
- Touch: CST9217 capacitive controller (I2C).
- Audio: ES8311 codec plus ES7210 echo cancellation, over I2S. Speaker out and the dual-mic array in.
- Power/sensors: AXP2101 PMIC with a lithium battery, QMI8658 6-axis IMU, RTC.
- Link to the host persona: BLE 5.0 LE (ESP-IDF NimBLE) or Wi-Fi, chosen per latency and range at bring-up.

## Two pipelines

1. Emotes. Convert the existing emote asset set to the panel's pixel format, load them as LVGL image or animation objects, and preload plus slot-swap for instant emote switching. This is the same preload/slot-swap idea the badge PoC needed, but trivial here because we own the framebuffer rather than pushing images through RCSP.
2. Voice. Bridge-persona text goes through TTS (host-side first, on-device later) to PCM, out over I2S through the ES8311 to the speaker. Voice-in is the dual-mic array through the ES7210 AEC, streamed to host STT, closing the bridge loop. This replaces the badge's pushed-AVI-over-BLE workaround with a real streaming audio path.

## Reuse from existing sseed-presence work

The emote assets in assets/, the bridge-persona and voice-synthesis logic, and the presence-intent framing from the carthing line all carry over. What changes is only the delivery layer: LVGL on an owned AMOLED framebuffer instead of RCSP image pushes, and I2S/ES8311 streaming instead of AVI-over-BLE. The badge RE work keeps value only if the badge form factor itself is later required.

## Bring-up order (each step validates the previous)

1. Board bring-up: ESP-IDF hello, LVGL on the AMOLED, touch events.
2. Emote render plus fast slot-swap from the converted asset set.
3. Audio out: play a PCM clip through the ES8311 to the speaker.
4. Control channel: BLE or Wi-Fi link to a host persona stub.
5. Wire the persona bridge: host drives emote selection plus TTS over the link.
6. Stretch: voice-in through the mic array to host STT for a two-way bridge.

## What I can stage before the board arrives

The ESP-IDF project skeleton, LVGL wired to the CO5300 panel geometry, the emote-asset conversion to the panel format, an I2S/ES8311 playback path, and a host-side bridge stub, all of which compile now and are testable the moment hardware is in hand. None of this requires a purchase or is irreversible, so it proceeds independent of the hardware decision. The firmware build target stays the hypervisor the build host (not the GPU box), consistent with the CFW-dev split.
