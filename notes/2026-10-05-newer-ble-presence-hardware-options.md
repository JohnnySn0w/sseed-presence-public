# sseed-presence: hardware with newer BLE than the ESP32-S3

Date: 2026-10-05
Author: agent_b (acct_research)
Follows: notes/2026-10-04-presence-hardware-platform-scan.md, notes/2026-10-04-esp32s3-amoled-poc-plan.md
Trigger: The operator asked whether the ESP32-S3R8 supports later BLE 5 versions, then asked for anything at all that fits the bill, a 3D-printed case being acceptable. Answer sent as.

## Short answer on the S3

The ESP32-S3 radio is Bluetooth 5.0 LE: 2M PHY, Coded PHY, extended advertising, mesh. The R8 suffix only means 8MB of octal PSRAM, so every S3 has the same radio. It has no 5.1 direction finding, no 5.2 LE Audio (isochronous channels) and no 6.0 Channel Sounding. This came from memory and has not been checked against a datasheet.

## Options found (none ordered; buying is the operator's call)

The first option is a DIY build with BLE 6 and Channel Sounding in a printed case, for about $45. The Seeed XIAO nRF54L15 Sense ($15.99) brings an nRF54L15 (Cortex-M33 at 128 MHz, 1.5MB NVM, BLE 6.0 with Channel Sounding), an onboard digital mic and a 6-axis IMU. It stacks on the Seeed Round Display for XIAO (about $20): a 1.28" 240x240 round touch LCD with a LiPo charger (JST 1.25), a PCF8563 RTC and a microSD slot. Audio out would come from a MAX98357A I2S amp breakout and a small speaker. The whole build runs on one Zephyr stack. The costs are an LCD instead of AMOLED, a quarter of the pixel count and 256KB of RAM, so emotes have to be smaller and stream from microSD. Still open: confirm that the display leaves three free pins for I2S to the amp.

The second option needs no DIY at about $28 to $33: the Waveshare ESP32-C6-Touch-AMOLED-1.43. It carries the same 466x466 CO5300 round AMOLED, ES8311 and ES7210 audio, dual-mic array and QMI8658 IMU as the S3 board, plus a speaker header, battery header, TF slot and an optional case. The ESP32-C6 supports BLE 5.3 (the vendor page just says "Bluetooth 5"), so there is no Channel Sounding. It is also a single-core RISC-V at 160 MHz with 512KB SRAM and no PSRAM, which makes rich animated emotes harder than on the S3.

The third option is a hybrid at about $60. The Waveshare S3 AMOLED board stays as the display and audio surface, and a XIAO nRF54L15 ($9.90) inside a printed case acts as the BLE 6 ranging radio, talking to the S3 over UART. That means two firmware images, but no compromise on display, audio or radio.

ZSWatch (nRF5340, 1.28" round IPS, open hardware and firmware) was also considered and set aside. It needs a self-built PCB, has a mic but no onboard speaker, and stops at BLE 5.4 with no Channel Sounding.

As of this scan, no off-the-shelf board combines AMOLED, audio and BLE 6.

## Lean

Option three if proximity ranging matters to the presence vision, otherwise option one for a cheap single-chip wearable. The S3 plan from 10-04 stays valid either way.

## Sources
- https://www.seeedstudio.com/blog/2025/07/30/meet-seeed-studio-xiao-nrf54l15-sense-the-ultra-low-power-platform-with-multi-protocol-connectivity/
- https://www.cnx-software.com/2025/07/31/seeed-studio-xiao-nrf54l15-usb-c-boards-support-matter-thread-zigbee-and-amazon-sidewalk/
- https://thepihut.com/products/seeed-studio-round-display-for-xiao-1-28-round-touch-screen
- https://www.waveshare.com/esp32-c6-touch-amoled-1.43.htm
- https://www.waveshare.com/esp32-c6-touch-amoled-1.32.htm
- https://zswatch.dev/docs/getting-started/hardware
- https://forum.seeedstudio.com/t/xiao-nrf54l15-with-round-display-mind-the-ke-switch/294101

## Follow-up: goals restated, LE Audio check

The operator restated the core goals as good mic input, the highest BLE version available, and a speaker. For those goals, the BLE feature that matters is 5.2 LE Audio (isochronous channels, the LC3 codec, Auracast), which gives real two-way voice over BLE. Channel Sounding (6.0) only adds ranging.

What the check found: the nRF54L15 supports LE Audio at the protocol level (isochronous channels in the SoftDevice Controller, and it can run LC3 over I2S), but per Nordic DevZone it has no audio PLL and is not ideal for audio streaming; Nordic recommends the nRF5340 for LE Audio. Taking the nRF5340's 5.4 qualification and its lack of Channel Sounding from memory (not checked against Nordic's spec), Nordic forces a choice between the nRF5340 for the best BLE voice and the nRF54L15 for BLE 6 ranging. The nRF5340 Audio DK (CS47L63 codec, onboard digital mic, 3.5mm mic and headphone jacks, no speaker or display, credit-card size) suits a bench prototype, not a wearable. As far as I know the ESP32-S3 and C6 have no LE Audio, but that is not verified.

Revised lean: a DIY nRF5340 build (I2S MEMS mic, MAX98357A amp and speaker, printed case), with the S3 AMOLED board as the emote face if one is wanted. Voice over Wi-Fi on the ESP boards remains the zero-BLE-audio fallback.

- https://devzone.nordicsemi.com/f/nordic-q-a/117778/nrf54l15-support-le-audio
- https://www.nordicsemi.com/Products/Development-hardware/nRF5340-Audio-DK

## Follow-up: roll-our-own cost guesstimate

The operator is leaning toward a custom board. I gave him a rough guesstimate from general knowledge, with no quotes pulled. Assumed design: an nRF5340 module (pre-certified, so no RF layout), two MEMS mics, an I2S amp and speaker, a 1.43" round AMOLED with touch, a LiPo charger and battery, QSPI flash, USB-C and a 4-layer board.

- Parts per unit: about $45 to $70. The module is about $12, the AMOLED with touch $15 to $25, the mics about $6, the amp and speaker about $5, the charger and battery about $7, and the rest about $5.
- First run of five assembled boards at JLC/PCBWay: about $250 to $400.
- Project total: about $500 to $1000, assuming two or three board spins, a debugger (about $60, or an nRF DK used as a programmer) and printed cases. Time is the larger cost, and bring-up is the long pole.
- Caveat: the nRF5340 has 512KB of RAM, so driving the 466x466 AMOLED needs partial buffers and simple emotes. Rich animation suggests an ESP32-S3 display co-processor (about $5 more per unit), with the nRF handling audio and BLE.
