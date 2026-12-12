# Presence badge decision: Waveshare ESP32-S3-Touch-LCD-1.85B (2026-10-14)

**Decision:** The operator bought the Waveshare **ESP32-S3-Touch-LCD-1.85B** as the hardware for the phased sseed-presence PoC. It replaces the plain 1.75-inch AMOLED as the lean. The ESP-VoCat remains a useful reference design; its rotating body/base is parked as a future-platform idea rather than part of this build.

This note captures the research that changed the recommendation. The exact suffix matters: `1.85B` is not the plain `1.85`, the `1.85C`, or the older `1.75C`.

Primary sources:

- [Waveshare 1.85B hardware documentation](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.85B)
- [Waveshare product/package listing](https://www.waveshare.com/ESP32-S3-Touch-LCD-1.85B.htm)
- [Waveshare examples, firmware and hardware files](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-1.85B)
- [`xiaozhi-esp32` explicit 1.85B board selection](https://github.com/78/xiaozhi-esp32/blob/main/main/CMakeLists.txt)
- [ESP-VoCat v1.2 hardware guide](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp-vocat/user_guide_v1.2.html)
- [Espressif Brookesia board support](https://docs.espressif.com/projects/esp-brookesia/en/latest/hal/boards/espressif.html)

## Why the earlier answer changed

The 2026-10-09 comparison correctly rejected the **1.75C** badge enclosure for G3 because it has no removable storage, then leaned toward the plain 1.75-inch board to recover microSD. The later **1.85B** combines both properties we wanted: a finished CNC badge enclosure and a microSD/TF slot. Carrying the 1.75C limitation over to the 1.85B was incorrect.

“TF card” is simply the older name for microSD. On the 1.85B it is not a token SPI attachment: Waveshare documents CLK, CMD and D0-D3, so the slot is wired for 4-bit SDMMC. That clears the local day-plus speech-store requirement.

## Selected hardware facts

| Area | ESP32-S3-Touch-LCD-1.85B | Consequence for the PoC |
|---|---|---|
| Package | 61.6 mm diameter, 14.6 mm thick CNC-aluminum badge enclosure | Smooth wearable form is materially better than VoCat's desktop-companion package |
| MCU | ESP32-S3R8, dual-core LX7 up to 240 MHz; Wi-Fi 4 and BLE 5 LE | Same ESP-SR-capable processor class used by the other leading candidates |
| Working memory | 8 MB PSRAM | Plausible for display + networking + audio/AFE; P2 must measure headroom |
| Persistent flash | 16 MB NOR | Firmware and a small emote set fit; bulk speech belongs on microSD |
| Display | 1.85-inch 360x360 ST77916 QSPI TFT LCD, RGB565; CST816S capacitive touch | Meets G1; one full frame is 259,200 bytes, about 253 KiB |
| Voice input | Two microphones through ES7210 | Meets the two-mic floor; beamforming/AEC quality remains a bench question |
| Voice output | ES8311 codec, PA control and enclosed speaker path | Meets G2 structurally; loudness and duplex behavior remain unmeasured |
| Local storage | microSD/TF over 4-bit SDMMC | Meets G3; use a 32 GB card for the PoC |
| Power | BQ27220 fuel gauge; charging/discharging through a 3.7 V MX1.25 2-pin battery header | Battery-aware firmware is possible; capacity/runtime remain to be measured |
| Other | QMI8658 six-axis IMU, PCF85063 RTC, USB-C programming/logging | Useful presence inputs and straightforward wired bring-up |

The optional Waveshare battery is 3.7 V / 500 mAh. The battery connector's voltage, **polarity** and physical envelope all need to match; a plug fitting is not proof of correct polarity. The product package lists the host and two SH1.0 four-pin cables, with the battery optional, so assume a data-capable USB-C cable and microSD card are separate.

## Read against the phases

**P0 — bring-up:** strong. Waveshare publishes ESP-IDF/Arduino examples and factory firmware. The upstream `xiaozhi-esp32` tree has a dedicated `waveshare/esp32-s3-touch-lcd-1.85b` board directory and has produced board-specific build artifacts, giving us a second integration reference. We still prove every peripheral independently rather than adopting either application wholesale.

**P1 — presence out:** strong. The local QSPI display can swap preloaded RGB565 assets without an upload round trip, while the ES8311/speaker path carries echo TTS independently. Eight MB PSRAM is not a blocker by inspection: a full 360x360 RGB565 frame is only about 253 KiB. It is still a shared performance budget, not storage.

**P2 — voice front end:** plausible, gated on measurement. ESP32-S3 can run ESP-SR AFE/VAD, and the board exposes two microphones through the ES7210. Waveshare describes the ES7210 as an “echo cancellation chip”; technically it is a multichannel ADC, not an AEC processor. Successful AEC requires a clean reference derived from the speaker playback plus the ESP-SR algorithm. The schematic/firmware path and real full-duplex cancellation therefore remain acceptance tests, not purchased capabilities.

**P3 — store and stream:** strong on hardware. The 4-bit SDMMC microSD slot clears the hard storage requirement. A 32 GB card leaves ample room for the planned day-plus retention even if early builds keep lossless or multichannel audio.

**P4 — any connection:** adequate. The device has 2.4 GHz Wi-Fi and BLE 5 LE. Known-network and phone-hotspot switching is firmware work; cellular remains later and pluggable.

**P5 — first-class echo node:** hardware-neutral. Per-device capture context, broker authentication and remote reachability remain echo/control-plane work.

## Why not VoCat for this build

| Trade | 1.85B | ESP-VoCat v1.2 |
|---|---|---|
| Wearability | Purpose-built smooth badge enclosure | Larger modular companion head/body form |
| Display | 1.85-inch 360x360 ST77916 QSPI LCD | Same size, resolution, controller and interface class |
| PSRAM | 8 MB | 16 MB; more simultaneous-workload margin |
| Flash | 16 MB | 16 MB in the v1.2 hardware guide |
| Removable storage | 4-bit SDMMC microSD | microSD over the documented one-wire SD bus |
| Battery | Optional 500 mAh; separate-battery option | Integrated 700 mAh package |
| Audio | Dual mic, ES7210, ES8311, speaker/PA path | Dual mic, ES7210, ES8311, named 3 W speaker |
| Software runway | Waveshare examples plus a ready xiaozhi board profile | First-party Espressif BSP, Board Manager and Brookesia support |

VoCat wins on memory margin, battery capacity, named speaker power and first-party software support. The 1.85B wins the property the operator will actually wear: the package. Its hardware still clears every phase structurally, so the integration advantages do not justify the awkward form factor. The VoCat rotating base remains interesting as inspiration for a later first-party SSEED platform, but importing or integrating it is explicitly not current work.

## Arrival checklist

- Exact board marking is `ESP32-S3-Touch-LCD-1.85B`.
- Data-capable USB-C cable is available.
- 32 GB microSD card is available and tested before enclosure assembly.
- If the ordered SKU did not include a battery: 3.7 V, MX1.25 2-pin, correct polarity and case fit are verified before connection.
- Preserve the factory firmware and run its peripheral tests before flashing the P0 image.
- Record idle, display-active, playback, capture and full-duplex current draw; do not project battery life from capacity alone.
- Treat speaker loudness, AEC reference/cancellation, thermal behavior and 8 MB PSRAM/CPU headroom as measured gates.
