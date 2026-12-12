# Meta Muse Gadget SDK reference (2026-10-31)

Added at the operator's request during Waveshare ESP32-S3-Touch-LCD-1.85B bring-up.

## Source and separate checkout

- Upstream: [facebookincubator/muse-gadget-sdk](https://github.com/facebookincubator/muse-gadget-sdk).
- Local checkout: `C:\Users\<user>\GitHub\muse-gadget-sdk` (a sibling repository, not vendored into sseed-presence).
- Clone URL supplied by the operator: `https://github.com/facebookincubator/muse-gadget-sdk.git`.
- Reviewed revision: `1b894f551e64416e2844452ec6056ec56d6a10f1`.
- License: Apache-2.0 with listed third-party exceptions; the Jollybot avatar is excluded from the Apache license. Check upstream LICENSE and README before reusing assets or components.

## What it provides

Meta's Muse Gadgets project includes ESP32 and Linux device SDKs, plus Android/iOS test apps. The ESP32 firmware pairs over BLE, joins Wi-Fi, and uses an encrypted Noise session to a VM with an optional home-network tunnel. Its display layer includes avatar, voice and settings UI. Normal Muse pairing requires an SDK token and the Muse app's developer mode; review the linked SDK terms before using that service.

The ESP32 documentation specifies **ESP-IDF v6.0.1**. The board-neutral power diagnostic and USB-free power sweep are useful references for P0 measurements; upstream documents the isolated diagnostic as not requiring pairing or a token.

## Relevance to our 1.85B

The reviewed tree includes a **Waveshare ESP32-S3-Touch-LCD-1.85C** profile: 360x360 ST77916 QSPI display, CST816 touch, ES8311 speaker DAC and ES7210 microphone ADC, with a 16 MB flash / 8 MB PSRAM configuration. These overlap with our selected 1.85B and make it a useful implementation reference for display, audio, memory allocation and power management.

**No exact 1.85B profile was found in the reviewed board catalogue.** The 1.85C profile is not verified for our hardware. Compare vendor schematics, GPIO assignments, panel initialization, reset/amp control and power circuitry before porting or flashing it. P0 peripheral tests and P2 AEC/headroom measurements remain required.

Use this as another reference alongside Waveshare's examples and xiaozhi. Adopting Muse's service, pairing or transport is not a decision to replace the SSEED/echo contracts in `docs/design.md`. No Muse firmware was built or flashed during this review.

## Reading entry points

Paths below are relative to the separate SDK checkout:

- `README.md`: project overview, service/token requirements and license exceptions.
- `esp32/README.md` and `esp32/AGENTS.md`: toolchain and firmware workflow.
- `esp32/devices/README.md`: board catalogue and 1.85C section.
- `esp32/devices/sdkconfig.muse-waveshare-s3-185c`: memory and power configuration.
- `esp32/components/muse/boards/board_waveshare_s3_185c.c`: panel, touch and codec integration.
- `esp32/docs/power/README.md`: power diagnostic porting and measurement workflow.

These observations are from the pinned local source, not hardware validation on our unit.

## Parity deep dive: 1.85B versus Muse's 1.85C V2 implementation

**Verdict:** substantial component and bus parity, but not binary or board-initialization parity. Create a dedicated 1.85B board implementation. The C image is not suitable to flash unchanged. Muse supplies useful UI, codec and transport infrastructure, but its selected audio path does not implement the full SSEED voice-front-end/store requirements.

Evidence reviewed on 2026-10-31:

- Muse revision above: `board_waveshare_s3_185c.c`, its `waveshare_s3_185c/st77916_init_185c.h`, `sdkconfig.muse-waveshare-s3-185c`, `muse_audio.c`, `muse_audio.h`, and board catalogue.
- Waveshare B source revision `7232af4c501c64d34215b73e1d8319376dfd9c19`, staged under `scratch/esp-bringup/vendor-185b`. Specific source paths below are relative to that checkout.
- [B documentation](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.85B), [B resources](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.85B/Resources-And-Documents), and the vendor's [Rev1.1 schematic](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-1.85B/blob/7232af4c501c64d34215b73e1d8319376dfd9c19/hardware/ESP32-S3-Touch-LCD-1.85B%20Rev1.1.pdf), visually reviewed.
- [C version history](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.85C) and [C V2 schematic](https://files.waveshare.com/wiki/ESP32-S3-Touch-LCD-1.85C/ESP32-S3-Touch-LCD-1.85C_V2.pdf). Muse's codec implementation is for **V2**. C V1 used PCM5101 and a digital microphone; a generic C comparison would be misleading.
- Our USB probe independently confirmed ESP32-S3 revision v0.2, 8 MB embedded PSRAM and 16 MB flash. It did not validate peripheral identities or board revision.

### Bus and GPIO matrix

Directions for audio data below are relative to the ESP32.

| Function | Our B: vendor BSP / Rev1.1 | Muse C V2 implementation | Port consequence |
| --- | --- | --- | --- |
| MCU / memory | S3R8, 16 MB flash, 8 MB PSRAM | Same capacity, octal 80 MHz PSRAM configuration | Good starting configuration; verify timing and partition layout separately |
| LCD | ST77916, 360x360, QSPI | Same controller, geometry and interface | Reuse display framework; verify panel initialization |
| LCD bus | CLK 40; D0/1/2/3 = 46/45/42/41; CS 21; BL 5 | Same assignments | Direct parity for data and PWM backlight |
| LCD reset | GPIO3 | TCA9554 address 0x20, output bit 1 | Remove expander dependency; reset via GPIO3 |
| Touch | CST816S; SDA 11, SCL 10, INT 4, reset 1 | CST816 driver; same bus/interrupt; reset through TCA bit 0 | Reset via GPIO1; validate coordinates and wake behavior |
| Shared I2C | SDA 11, SCL 10; factory BSP uses I2C controller 1 | Same wires; controller 0 | Controller number is software choice; keep all device handles on one selected bus |
| Codec clocks | MCLK 2, BCLK 48, LRCK 38 | Same | Strong electrical reuse candidate |
| Codec data | TX 47 to ES8311, RX 39 from ES7210 | Same | Strong electrical reuse candidate |
| Amplifier enable | GPIO9 | GPIO15 | Mandatory change; GPIO15 is the B's SD clock |
| Audio devices | ES8311 DAC + ES7210 ADC | Same chip pair | Codec APIs reusable; modes and channel layout need B-specific configuration |
| Battery | BQ27220 over I2C | ADC1 channel 7 / GPIO8, 200K/100K divider | Replace ADC estimate with gauge driver |
| GPIO8 | QMI8658 INT1 through schematic R51 | Battery voltage ADC input | C battery readings are invalid on B |
| microSD | 4-bit SDMMC: CLK 15, CMD 14, D0 16, D1 17, D2 12, D3 13 | No mount/storage implementation in selected C board file | Add B SDMMC integration; preserve GPIO15 ownership |
| IMU | QMI8658 at 0x6B | No IMU hooks in selected C board file | Additional B driver/integration |
| RTC | PCF85063 at 0x51, interrupt 6 | No RTC integration in selected C board file | Add if needed for retained timestamps |
| BOOT | GPIO0, active low | GPIO0, active low | Button helper reusable |
| USB / UART | Native USB 19/20; UART0 TX43/RX44 | Native USB Serial/JTAG | USB bring-up matches; no direct UART needed so far |

This matrix compares the actual selected Muse implementation with the B vendor source. A peripheral absent from that file is not necessarily absent from the physical C board: the C documentation also lists microSD and an RTC.

### Initialization blockers and display details

Muse's `init()` adds a TCA9554 device and immediately writes its configuration and output registers, using error-return checks. The B schematic has direct reset nets and no corresponding expander. **Inference:** on an unmodified B this initialization will fail at the expander transaction before the UI can start. This is more than a cosmetic board-name mismatch.

The C code configures *all* expander pins as outputs and drives them high; do not carry that initialization into a B port. Use the B BSP's GPIO reset sequence instead. Muse declares a TE pin on GPIO18 but its displayed panel setup uses no tear-avoidance mode; do not assume the declaration alone establishes synchronized refresh.

The B factory BSP includes two ST77916 initialization tables. It reads panel ID using `(0x0B << 24) | (0x04 << 8)` and selects version 1 for `00 7f 7f 7f`, version 2 for `00 02 7f 7f`, otherwise retaining the driver default. Muse hardcodes its C panel table. Identical controller names therefore do not prove identical panel tuning. Preserve B ID detection and tables for initial bring-up; measure orientation, color order, brightness and sleep/wake on the unit.

Vendor evidence: `examples/factory/components/esp32_s3_touch_lcd_1_85B/esp32_s3_touch_lcd_1_85B.cpp` and `include/bsp/esp32_s3_touch_lcd_1_85B.h` in the same component.

### Audio: shared hardware, different capture behavior

The B Rev1.1 schematic shows two analog microphones into ES7210 MIC1 and MIC2. ES8311 differential outputs OUTP/OUTN also pass through a passive network into ES7210 MIC3P/MIC3N. This confirms an **analog DAC playback-reference route**, before the speaker amplifier. It does not measure cancellation quality or include speaker/amp distortion in the reference.

The B factory BSP explicitly enables `ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3` for voice capture and documents four-slot TDM. Its `bsp_extra` voice path describes RX 4x16 / TX 2x32. That is stronger evidence than the vendor's marketing description of the ADC as an echo-cancellation chip. AEC still needs a software algorithm.

Muse's C board enables only MIC1 and MIC2 with standard stereo 16-bit I2S. Its board descriptor sets `mic_slot = 0`. `muse_audio_read()` selects that single slot and applies an 80 Hz high-pass filter at 16 kHz. The inspected path neither feeds the MIC3 reference nor performs beamforming or AEC. Setting `mic_slot = -1` would average the channels; averaging is not beamforming. Muse's hold-to-talk behavior is also different from our VAD-driven continuous front end.

There is another configuration difference to verify: the B factory speaker setup uses `use_mclk = true`, while Muse's C codec setup uses `false`, despite assigning the same physical MCLK pin. Start from the B's working clock mode and validate sample rate, channel order and full-duplex stability before changing it.

The B documentation's quick-reference table labels codec addresses 0x30 and 0x80 as seven-bit addresses. The schematic/source resolve the inconsistency: ES8311 is **0x18 seven-bit**, ES7210 **0x40 seven-bit**; 0x30/0x80 are shifted forms. `audio_codec_new_i2c_ctrl()` takes the shifted constants, while an I2C scan/probe uses seven-bit addresses. BQ27220 is 0x55. Do not copy the table's address labels literally into a bus probe.

### Power and storage parity

The B schematic has an ETA6098 charger, a BQ27220 gauge/current-sense path, MP1605 regulator and separate physical push-button power-latch circuit. The manufacturer says the PWR button cannot be customized. Muse's C `read_power()` instead estimates charge from a divider, always reports `charging = false`, and infers USB presence from an attached Serial/JTAG host. That is not valid B battery/charge telemetry. A connected USB host is also different from a charge-only USB supply.

The C `power_off()` turns off/sleeps the panel and enters deep sleep with GPIO0 wake. It does not implement the B physical power latch. A B port should explicitly distinguish firmware sleep from physical power-off and validate wake sources on battery and USB.

The B SDMMC wiring provides the required storage interface, but the selected Muse C implementation supplies no day-long VAD-positive recording, retention policy, offline queue or replay into echo. Those are application work. Panel buffers, Wi-Fi/BLE, decoding and AFE still share 8 MB PSRAM and internal DMA RAM; matching capacities does not establish simultaneous-workload headroom or runtime.

### Port scope and acceptance checks

1. Add a separate B board selection/overlay; keep the C profile intact. Reuse its S3 memory/UI foundations after checking the B's partition needs.
2. Replace TCA initialization/reset with GPIO3/GPIO1; set PA to GPIO9; remove GPIO8 battery sampling. Bring up B panel ID selection and touch first.
3. Bring up speaker and both microphones using B clock configuration, then four-slot reference capture. Identify each captured channel with isolated mic stimulus and playback. Confirm MIC3 tracks playback without relying on acoustic pickup.
4. Integrate ESP-SR AFE/VAD with two microphones plus reference, and measure residual echo/double-talk under simultaneous display/network load. Do not treat Muse's mono high-pass path as P2 completion.
5. Add BQ27220 telemetry, SDMMC mount/read/write, and needed RTC/IMU support. Check USB/charge-only/battery states, panel sleep/wake and SD coexistence with playback.
6. Adapt application transport to echo's PCM/TTS/lifecycle contracts and implement G3 storage/reconnection behavior. Muse pairing/token/Noise transport does not itself satisfy those contracts.

**Assessment:** a feasible source-level port with substantial reusable infrastructure, not a pin-compatible firmware swap or a completed SSEED node. Exact panel variant, AEC effectiveness, speaker level, current draw and concurrent memory/CPU headroom remain hardware measurements. No build or flash was performed for this comparison.
