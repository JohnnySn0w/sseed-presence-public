# sseed-presence hardware: ESP32-S3 AMOLED vs the JieLi badge, and the Nordic / BLE-6 question

Date: 2026-10-04
Author: agent_b (acct_research)
Trigger: The operator flagged the Waveshare ESP32-S3-Touch-AMOLED-1.75C as possibly outclassing all the badge/CFW work for sseed-presence, and asked whether there are comparable gadget platforms on Nordic silicon or supporting BLE 6.

## What sseed-presence actually needs

The PoC target is a physical rich-presence surface for a bridge persona: fast rich emote display and a synthesized voice out of a speaker, PoC-grade. The JieLi badge path has been paying a heavy reverse-engineering tax to get there: the H01 base-CFW flash is still an open go, the emote path needed the RCSP static send route after error-08 turned out to be a wrong-stack dial push (T-4437), audio out works only as a pushed AVI with no streaming until an audio-streaming CFW lands (T-4327), and the badge has no microphone, so voice-in is impossible on that hardware at all.

## The Waveshare board collapses most of that tax

Waveshare ESP32-S3-Touch-AMOLED-1.75C, from the product page:
- ESP32-S3R8, dual-core LX7 at 240 MHz, 8 MB PSRAM, 32 MB flash.
- 1.75-inch round AMOLED, 466x466, 16.7M colors, CO5300 driver, CST9217 capacitive touch, QSPI, 700 cd/m2.
- Audio: ES8311 codec plus an ES7210 echo-cancellation chip, onboard speaker pads, and a dual-microphone array.
- QMI8658 6-axis IMU, RTC, AXP2101 PMIC with a lithium-battery header, USB-C, CNC aluminum case.
- Connectivity: 2.4 GHz Wi-Fi and Bluetooth 5.0 LE.

For the PoC this is a near-ideal fit and it removes the reason most of the badge arc exists. The display is a higher-resolution panel than the badge's 360x360 and is driven through open ESP-IDF plus LVGL, so arbitrary emotes render at will with no CFW and no RCSP fight. Audio out is an I2S path through the ES8311, so synthesized voice is a solved problem rather than a pushed-AVI workaround. And the dual-mic array means voice-IN becomes possible for the first time, which the badge hardware could never do. The operator's read is correct: for the presence-surface PoC this board outclasses the JieLi badge path. The cost is that it abandons the sunk RE investment in the badges and is a round AMOLED puck in an aluminum case rather than a wearable-badge form factor, so the badge work keeps value only if the specific badge hardware or form factor is itself the requirement.

## The BLE question: it is BLE 5.0, and that is the one real gap

The ESP32-S3 is Bluetooth 5.0 LE. No ESP32 part has BLE 6 or Channel Sounding yet (the newer C6/C5/H2 parts top out around BT 5.3/5.4). So the board that wins on display and audio does not give the newest BLE.

BLE 6.0's headline feature is Channel Sounding: precise, security-hardened distance measurement between two BLE devices using both phase and timing. That is directly relevant to a presence device, because it turns "is someone near" into an actual measured range rather than a crude RSSI guess. Neither the badge nor the ESP32-S3 can do it.

## Comparable platforms on Nordic / BLE 6

Two separate findings, because no single board satisfies both halves today:

1. BLE 6 and Channel Sounding exist on Nordic silicon now. The nRF54L15 is a Cortex-M33 at 128 MHz with a RISC-V coprocessor, roughly double the nRF52840's compute at lower BLE power, with Bluetooth LE 6.0 and Channel Sounding, TrustZone, and NFC. It ships as the nRF54L15 DK, the compact nRF54L15 Connect Kit (BLE 6.0 LE plus 802.15.4 plus NFC), and most interestingly the nRF54L15 Tag, a 33 mm coin-cell prototyping tag with two on-board antennas specifically for Channel Sounding ranging, about $30 through Farnell/Rutronik. Nordic demonstrated Channel Sounding on it at Embedded World 2026.

2. There is no off-the-shelf Nordic board with a round AMOLED plus speaker like the Waveshare. The closest all-in-one Nordic gadget is the LilyGo T-Echo family (nRF52840): the T-Echo Card has an I2S Class-D amp with an 8-ohm speaker, a digital MEMS microphone, NFC, and solar, and the T-Echo Lite adds a 1.22-inch e-paper display and an ES8311 audio keyboard shield. But it is e-paper, not AMOLED, so it cannot do fast rich emotes, and it is BLE 5, not BLE 6. The Seeed XIAO nRF52840 Sense is a thumb-sized BLE 5 module with a PDM mic and IMU but no display. The round-AMOLED-plus-audio all-in-one niche is, as of now, an Espressif-ecosystem thing (Waveshare and LilyGo's ESP32-S3 T-series), not a Nordic one.

## Recommendation (a lean; the platform call and any purchase are the operator's)

1. Build the presence-surface PoC on the Waveshare ESP32-S3 AMOLED. It is the fastest route to the actual goal (emotes plus voice, now plus voice-in) on an open SDK, and it retires the JieLi CFW blockers rather than waiting on them.
2. Treat BLE 6 Channel Sounding as a separate, genuinely new capability, not a reason to reject the Waveshare. If proximity-awareness is part of the sseed-presence vision, evaluate an nRF54L15 Tag (about $30) as a ranging layer in parallel, or plan a hybrid (ESP32-S3 as the display-and-audio surface, nRF54L15 as the ranging radio). A single Nordic board that does both does not exist yet, so going pure-Nordic today means a two-chip build plus integrating an AMOLED and a codec yourself, which gives back the speed advantage the Waveshare provides.
3. Purchasing hardware and pivoting the sseed-presence platform are goal-level and money decisions, so they are the operator's to make. This note is the analysis to decide from; nothing is ordered.

## Sources
- Waveshare ESP32-S3-Touch-AMOLED-1.75C: https://www.waveshare.com/esp32-s3-touch-amoled-1.75c.htm
- nRF54L15 Channel Sounding (Embedded World 2026): https://www.electromaker.io/blog/article/nordic-demonstrates-bluetooth-channel-sounding-with-nrf54l15-at-embedded-world-2026
- nRF54L15 Connect Kit (BLE 6.0): https://www.cnx-software.com/2025/09/03/nrf54l15-connect-kit-a-compact-bluetooth-6-0-le-802-15-4-and-nfc-development-board/
- nRF54L15 Tag (Channel Sounding ranging): https://www.cnx-software.com/2026/06/23/nordic-nrf54l15-tag-prototyping-platform-supports-bluetooth-channel-sounding-matter-edge-ai/
- LilyGo T-Echo Lite (nRF52840 + e-paper + ES8311 audio): https://linuxgizmos.com/lilygo-t-echo-lite-kit-pairs-nrf52840-with-lora-and-1-22-inch-e-paper-display/
