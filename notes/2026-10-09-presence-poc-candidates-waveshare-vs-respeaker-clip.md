# Presence PoC candidates: Waveshare ESP32-S3-Touch-AMOLED-1.75C vs Seeed reSpeaker Clip (2026-10-09)

> **Historical comparison, superseded for purchasing on 2026-10-14.** The selected and ordered device is the Waveshare ESP32-S3-Touch-LCD-1.85B. Unlike the 1.75C evaluated here, the 1.85B combines the badge enclosure with a 4-bit SDMMC microSD/TF slot. See [the current decision note](2026-10-14-presence-badge-decision-waveshare-1.85b-vocat.md).

The operator sent both as PoC candidates for the presence surface. The bar is the README PoC goal: fast emote display plus synthesized voice out the speaker.

Sources: [Waveshare docs](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.75C), [Seeed datasheet 100020126 (PDF, updated 2026-10-08)](https://files.seeedstudio.com/Bazaar/product_pdf/100020126.pdf), Waveshare store listing via search (price).

## Waveshare ESP32-S3-Touch-AMOLED-1.75C

- **SoC:** ESP32-S3R8 (dual LX7, 240 MHz), 8 MB PSRAM, 32 MB NOR flash.
- **Display:** 1.75" round AMOLED, 466x466, CO5300 over QSPI. Capacitive touch (CST9217, I2C).
- **Audio:** ES8311 codec plus ES7210 ADC, a dual-mic array with echo-cancellation circuitry, and an onboard speaker. The amp part is not named.
- **Other hardware:** AXP2101 PMIC with an MX1.25 Li-ion connector, QMI8658 IMU, an RTC, and PWR/BOOT buttons.
- **Radio and USB:** Wi-Fi 4 and BLE 5. USB-C for flashing and serial.
- **Build and price:** CNC aluminum badge-style case. SKU 33691 includes a battery, 33692 does not. About US$40-42 on Waveshare's store.
- **Toolchain:** ESP-IDF and Arduino. It is an open, documented chip with standard LVGL panel drivers, so there's no RE or CFW work and no auth handshake.

## Seeed reSpeaker Clip (SKU 100020126)

- **What it is:** a wearable AI audio recorder, 3.5x3.5 cm.
- **Chips:** nRF5340 plus nRF7002.
- **Mics:** dual PDM mics, 16 kHz, 360° pickup to about 3 m.
- **Display and outputs:** a 0.5" 88x48 OLED. Outputs are a vibration motor and an action button. **No speaker.**
- **Radio and storage:** BLE 5.3 and Wi-Fi 6, 2 GB local storage. Battery life 14-18 h.
- **SDK:** firmware SDK on nRF Connect SDK, plus app SDKs in Swift, Kotlin and Python. BYO STT/LLM keys.
- **Price and shipping:** $75.90. A PCB shortage means new orders ship from late October.

## Read against the PoC goal

| PoC need | Waveshare 1.75C | reSpeaker Clip |
|---|---|---|
| Fast emote display | Strong: 466x466 AMOLED. PSRAM frame buffer plus 32 MB flash hold a preloaded emote set, and slot swaps are local | Fails: an 88x48 status OLED |
| Voice out | Yes: codec plus speaker. Audio streams over Wi-Fi, which avoids the badge's A2DP/BLE-AVI hacks | No speaker |
| Voice in / presence sensing | Yes: dual mic with AEC (the JieLi badges have no mic) | Its core strength: far-field 360° capture, all-day battery |
| Openness | Fully open ESP-IDF | Open nRF Connect SDK |
| Effort to first demo | Days, since standard ESP32-S3 plus LVGL is well-trodden | N/A for display |

**Verdict:** the Waveshare board meets both halves of the PoC goal natively and replaces the JieLi CFW path, which is gated on reverse engineering and download-mode recovery. The Clip is not a display candidate. It fits the *input* side of presence (ambient voice capture), not the emote surface. Unverified: whether the xiaozhi-esp32 voice-assistant firmware has a ready board profile for the 1.75C (search found one only for the 1.43C sibling), plus the speaker's loudness and the battery life on AMOLED.

## Against the voice-in objectives (README, the operator)

**Storage arithmetic (the operator: plan for 2-4 mic arrays at 16 kHz).** Raw 16-bit PCM is 32 KB/s per mic, so 2 mics are about 230 MB/h and 4 mics about 460 MB/h. FLAC is roughly half of that (speech estimate, unmeasured). Multichannel Opus is about 15-30 MB/h. One beamformed Opus channel at about 16 kbps is about 7 MB/h.
- A day with about 4 h of speech: 1-2 GB raw, about 0.5-1 GB FLAC.
- Worst case, 4 mics recording 16 h raw: about 7.5 GB.
- A 32 GB microSD holds several days, and about 128 KB/s of writes is trivial for an SD card.
- Keep stored audio raw or lossless if direction-of-arrival or re-beamforming from storage is wanted, because lossy codecs can damage the inter-channel phase and timing. Otherwise store one cleaned channel.
- On-board flash cannot meet objective 1 at any of these rates, so microSD is a hard requirement.

**1.75C (badge case) fails objective 1.** The docs list no microSD slot and only 32 MB of NOR flash, which is shared with the firmware and the emote set.

**The plain ESP32-S3 1.75" AMOLED (non-C) fixes it.** Same CO5300 466x466 panel, CST9217 touch, dual mics and IMU/RTC, plus a **microSD slot** and an 8 Ω 2 W speaker on a header. Flash is 16 MB, and there's no metal case. Variants are standard, case, and GPS. Source: retailer listings ([The Pi Hut](https://thepihut.com/collections/maker-store/products/esp32-s3-1-75-amoled-round-touch-display-dev-board-466x466)). Waveshare's own page for the non-C was not read.

**Objective 2 (the gate model).** ESP32-S3 runs Espressif ESP-SR: an AFE (AEC/NS), VAD and WakeNet wake word. That covers "human speech heard". "Qualifies to stream" beyond a wake word needs a small custom classifier, which is plausible on an S3 with 8 MB PSRAM but untested. The reSpeaker Clip has 2 GB of storage (about 140 h), which passes objective 1 easily, but its nRF5340 gate capacity is unassessed, and it has no display or speaker.

**Historical lean:** the plain 1.75 with microSD was the single-device lean on 2026-10-09. The 1.85B superseded it on 2026-10-14 because it preserves microSD while providing the smoother badge package.
