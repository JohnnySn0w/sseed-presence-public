# Mote ESP32-S3 1.85B P0 hardware bring-up (2026-11-01)

**Current state:** the physical Waveshare ESP32-S3-Touch-LCD-1.85B now boots the dedicated Muse B firmware. Build, image validation, flash verification and serial runtime checks passed. Interactive checks also pass visible display output, touch navigation, speaker playback, both microphones, Wi-Fi, battery operation and visible screen sleep/wake. ESP-SR AFE runs continuously on MIC1, MIC2 and the wired MIC3 playback reference at the full 16 kHz capture rate; speaker residual falls to 0 to 3 LSB after boot convergence and speaker-only playback sends no uplink. The operator's speech reaches the uplink on the local MQTT bench, and talking over a reply stopped it in two human passes (T-5800); the bench mirrors the firmware's `/mote` topic, which Echo's daemon does not read yet (T-5852, T-5854). BOOT tap/hold push-to-talk and Auto/Live/Capture modes landed 2026-11-02 (T-5855), along with a BQ27220 power logger (`>gauge`, 500 mAh design capacity) and a microSD mount probe (`>sd`, no card in the slot yet) for T-5856. IMU and RTC support are not implemented, and the current sleep path blanks the panel without entering true low-power sleep (T-5782).

**Working codename:** **Mote**. The name applies to this physical presence node, not the SSEED Presence project or protocol, and is intentionally easy to change.

This continues the historical [2026-10-31 handoff](2026-10-31-esp32s3-185b-progress.md). The [design](../docs/design.md) remains the requirements anchor, and the [build flow](../docs/esp32-buildflow.md) is the operational runbook.

## Environment and unit

- Headless host: the hypervisor, the build host (`badge-cfw`), Debian 12, Docker, 4 vCPU and 4 GB RAM.
- Toolchain: ESP-IDF 6.0.1 image pinned by `tools/esp32/toolchain.json`.
- Native serial tooling: esptool 5.6.0 in the build host `/opt/esp-tools/venv`.
- Device path: `/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_00:00:5E:00:53:F4-if00`.
- Unit: ESP32-S3 revision 0.2, 16 MB flash, 8 MB AP octal PSRAM, MAC `00:00:5E:00:53:f4`.
- The LXC mapping lacks USB VID/PID metadata, so esptool operations must pass `--before usb-reset` explicitly.

## Recovery state before writing

A fresh full 16 MB read was performed twice before flashing. The two files were byte-identical:

- the build host: `/root/esp-backups/mote-factory-<device-mac>-16mb.bin`
- the hypervisor host copy: `/root/esp-backups/mote-factory-<device-mac>-16mb.bin`
- Size: 16,777,216 bytes
- SHA-256: `df08fa129bed3145407b04b46442873a3ae3741f85e8e816b562974b95b34bdc`

The earlier Windows backup remains recorded with SHA-256 `96a6dd2449b7c84727fed6d1b57a780124eb80f8a172433a7761e6d1ff4111c2`. It differs from the fresh the hypervisor image. Mutable factory/NVS state may explain the difference, but that was not proven because the earlier file was not available beside the new reads for a partition-level comparison. The two fresh reads are deterministic. A restore has not been exercised.

## Independent P0 smoke image

The no-peripheral smoke target was clean-built twice and deliberately flashed first. esptool verified each write. The running firmware reported stable five-second heartbeats and all 8 MB of PSRAM:

```text
I (...) mote-p0: alive; free heap 8745656; PSRAM free 8386192/8388608
```

The current app binary is 170,240 bytes with SHA-256 `e3922b3219d9414a87e0ac35f6497795858513a49fffa43ae42787f38f2af9b0`. This establishes the container toolchain, native USB console, flash path, application boot and PSRAM operation independently of the larger Muse port.

## Dedicated Muse B build and flash

Muse SDK revision `1b894f551e64416e2844452ec6056ec56d6a10f1` was staged with the tracked `firmware/muse-185b` overlay. The clean pinned-container build completed all 2,202 steps. Generated configuration selected:

- `CONFIG_MUSE_BOARD_WAVESHARE_S3_185B=y`
- `CONFIG_IDF_TARGET="esp32s3"`
- `CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y`
- `CONFIG_SPIRAM_MODE_OCT=y`
- `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`
- `CONFIG_GADGET_SDK_TOKEN=""`

The generated dependency lock remained byte-identical to the tracked lock, SHA-256 `e12e3843c201e25d5baba439eb456e19be8c404aea272dd697f4ab958f64fe44`.

`muse-gadget.bin` is 2,166,784 bytes, SHA-256 `ff840d4c80aeef4f3eb9c6101bc07d0826b292d52b9d39767559d72e6ada2897`. esptool validated its ESP32-S3 header, 16 MB/DIO/80 MHz flash settings, checksum and appended image hash. All files referenced by `flasher_args.json` existed. The full bundle was written at the generated offsets and each write was hash-verified:

| Offset | Artifact | SHA-256 |
| --- | --- | --- |
| `0x0` | `bootloader/bootloader.bin` | `5b538c4911d76b0ccb77da14372f8bd8a8131f89eee350a93443218a81caf77d` |
| `0x10000` | `partition_table/partition-table.bin` | `ffa95286aed5ff575aebea506fda45007d7066bd5278c3f3a65a960b9d599bb6` |
| `0x1d000` | `ota_data_initial.bin` | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |
| `0x20000` | `muse-gadget.bin` | `ff840d4c80aeef4f3eb9c6101bc07d0826b292d52b9d39767559d72e6ada2897` |

The ESP-IDF 6.0 command-line interface no longer accepts the script's old `idf.py -j` placement. `tools/esp32/build-muse.ps1` now sets `CMAKE_BUILD_PARALLEL_LEVEL` on the container and invokes `idf.py` without `-j`; the equivalent Linux-volume build passed. The PowerShell wrapper still needs its normal CI execution after the change is pushed.

## Physical runtime evidence

A reset-from-start IDF monitor capture established:

- Bootloader loads the signed app from `ota_0`; 16 MB QIO flash and 8 MB octal PSRAM initialize successfully.
- Firmware identifies `Waveshare ESP32-S3-Touch-LCD-1.85B`.
- ST77916 panel creation succeeds; LVGL starts and builds a 360×360 UI.
- CST816S responds with IC ID 181 and registers as a touch input device.
- ES8311 speaker codec and ES7210 mic codec open at 16 kHz; MIC1 and MIC2 are enabled.
- The audio self-test measures both channels and reports capture/playback clocks near 16 kHz.
- Wi-Fi scans complete and BLE advertises as `MuseGadget-XXXXXX`.
- Heartbeats remain stable through at least 40 seconds with about 4.8 MB PSRAM free after initialization.

One `GPIO isr service already installed` error is logged while touch initializes. Touch registration and the LVGL task both succeed immediately afterward, so it did not block this run; remove or downgrade the duplicate registration in a later cleanup if it persists.

## Interactive peripheral sweep

The operator performed the human-observable side of the bench checks over chat while Agent_b drove the serial hooks:

| Gate | Result | Evidence |
| --- | --- | --- |
| Visible panel/UI | Pass | The operator reported the loaded UI looked correct. The framebuffer snapshot hook is disabled in this non-bench build, so no screenshot artifact was produced. |
| Touch navigation | Pass | The operator navigated to the Wi-Fi surface and reported it good. |
| Speaker | Pass | Serial `m` decoded and played the built-in 3.67-second MP3; the operator reported sound was fine. |
| Physical microphones | Pass | The operator reported the microphones working, consistent with the earlier two-channel level/clock self-test. The unit has two acoustic microphones; ES7210 MIC3 is the wired speaker-reference input, not a third microphone. |
| AEC | Pass, including human barge-in | The earlier raw path had no cancellation. ESP-SR 2.6.1 consumes MIC1, MIC2 and the MIC3 reference at the full 16 kHz rate since capture was decoupled from AFE feed (T-5800). Residual falls to 0 to 3 LSB about 1.5 s after boot; six 10.7-second speaker-only passes sent no uplink. The operator's speech opened the uplink with nothing playing, and talking over a 10.7-second reply sent `tts.killed` about 3 s in, twice. Earlier ERLE figures and the talk-over were measured while the feed loop dropped about 38% of input and are superseded. |
| Saved Wi-Fi and fallback | Pass | Two profiles were stored without putting credentials in Git or notes. The second AP was unavailable; Mote fell back to the first, obtained an address and stayed connected. |
| Battery handoff and gauge | Pass | Mote ran for 28 seconds after USB removal and stayed responsive; the operator confirmed operation. The BQ27220 trace measured 100% and 4.105 V to 4.052 V, then detected USB return. |
| Visible screen sleep/wake | Pass | Serial sleep/wake visibly blanked and restored the screen; the operator confirmed both transitions. |
| True low-power sleep | Fail | `esp_lcd_panel_disp_sleep` reports unsupported, the trace records zero sleep residency, and both I2S `APB_FREQ_MAX` locks remain held. Tracked as T-5782; visible blanking is not a power-optimization pass. |

## AEC input channel map

The B overlay now opens ES7210 MIC1, MIC2 and MIC3 as four logical 16-bit words packed into two physical 32-bit Philips slots. Playback and capture remained active together during a deterministic PRBS test. The measured buffer order agrees with [Waveshare's factory Xiaozhi path](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-1.85B/blob/7232af4c501c64d34215b73e1d8319376dfd9c19/examples/factory/components/bsp_extra/include/bsp_board_extra.h#L8-L12): `slot 0 = MIC3 playback reference`, `slot 1 = MIC1`, `slot 2 = unused`, `slot 3 = MIC2`. The legacy mono Muse path therefore selects slot 1.

At 16 kHz, speaker volume 60, a -12 dBFS stimulus and 0 dB input gain, the wired reference measured -57.7 dBFS with negative correlation -0.517 and a 666-sample pipeline lag (41.62 ms). MIC1 measured -37.5 dBFS, correlation -0.380 and 671 samples (41.94 ms); MIC2 measured -37.3 dBFS, correlation -0.424 and 669 samples (41.81 ms). The unused word remained at -93.6 dBFS. Relative to the reference, the acoustic paths arrived about 0.31 ms and 0.19 ms later. The reference is cleanly distinguishable but roughly 20 dB below the acoustic pickup in this stimulus, so AFE integration should preserve per-channel gain control and remeasure at operating playback levels.

The B overlay deinterleaves those slots into ESP-SR 2.6.1's `MMR` input and exposes its processed mono stream and WebRTC VAD state to the Muse voice path. A capture task at priority 7 is the sole codec reader: it reads 16 ms blocks into a 512 ms PSRAM ring, and the feed task (priority 6) drains whole 1024-sample blocks into ESP-SR while voice fetches processed frames. The I2S DMA rings use four 160-frame descriptors per direction (40 ms), which cost about 6 KiB of DMA-capable SRAM (runtime minimum free fell from 28 to 22 KiB); the public codec reads and writes remain 20 ms chunks.

The first AFE integration read the codec inside the feed loop over two 80-frame descriptors (10 ms). `feed()` takes 38 to 46 ms per 64 ms block, so RX overran on every block: rate counters measured 9.2 to 10.8 kHz captured of 16 kHz. Decoupling alone reached 12.7 kHz because any preemption of the reader beyond 5 ms still overran the 10 ms ring; the 40 ms ring brought capture to 15,950 to 16,040 Hz with no ring drops and output keeping pace. `muse_aec_pause()` (codec power, the loopback tests) now waits for both tasks: the feed task discards its partial block and the queued ring, which predate the pause, before an AFE reset can run. On hardware, `>test.loopback` paused cleanly, ran its exclusive-codec channel map and returned capture to 16 kHz.

At the full rate, the built-in PRBS `test.loopback` measured raw MIC1 at -37.3 dBFS and processed output at -100.0 dBFS: **62.7 dB ERLE** with VAD 0% over 3.23 s. The synthetic-speech `test.loopback=voice` run measured 31.6 dB speaker-only ERLE with VAD 0% across the 3.87 s window, onset included; with reversed synthetic near-end speech injected at -12 dB during playback, the processed output retained it at correlation 0.996, gain -0.2 dB and 32 ms lag, and VAD reported speech 95% of the time. The bench tap on a fresh boot recorded speaker residual peaks of 1632, 318 and 69 LSB in the first three half-seconds while the filter converged, then 0 to 3 LSB for the rest of a 10.7-second reply; three later replies never raised VAD and peaked at 15 to 103 LSB around onset. The earlier 9.5 to 13.6 dB ERLE readings, the residual bursts that tripped VAD, and the talk-over were all taken on input with a gap in every block. Two experiments from that period are kept for their negative result: VAD mode 3 stopped residual triggers but also missed the operator's speech with nothing playing, and halving playback level roughly halved the residual, so the bursts were not speaker nonlinearity.

The uplink gate (`muse_voice_gate.h`, host test `test_voice_gate.c`) wraps AFE VAD in a 260 ms pre-roll and a 500 ms tail and holds, discarding pre-roll, during three windows: the first 1.0 s of reference after boot, the first 0.8 s of each reply, and 1.5 s after an MQTT (re)connect. VAD that is still high when a hold ends counts as echo hangover, since ESP-SR keeps VAD high for `vad_min_noise_ms` (1000 ms), so the gate opens only on a fresh rising edge. A playback wait longer than the 40 ms TX DMA restarts the reply-onset hold. The fresh-boot convergence burst is the measured case these protect against at full rate; the per-reply onset hold is now precautionary.

The first human test at full rate showed the 0 dB AFE gain was too low: The operator's speech at conversational distance reached the AFE output at peaks of 40 to 120 LSB (about -50 dBFS) and WebRTC VAD fired once in 25 s. The AFE now runs MIC1/MIC2 at +12 dB with the MIC3 reference raised by the same amount, so the mic/reference ratio is unchanged; raw peaks during a 10.7-second reply reach about 13k with no clipped samples, and his speech then opened the uplink for its full 21 s. That gain exposed the remaining leak: ESP-SR's AEC loses its converged filter while it processes input with a silent reference. On one stream with silent gaps, the residual at each reply onset peaked at 27 LSB after 0.5 s of silence, 244 after 2 s and 935 after 8 s, and both WebRTC VAD and VADNet called it speech. The AEC is now bypassed from 0.5 s after each reply drains until the next reply starts (`muse_aec_far_active`), which keeps the filter converged: after 15 s idle the onset residual stayed at 11 to 49 LSB, the room floor, three 10.7-second replies never raised VAD, and four kill-armed speaker-only passes sent no uplink. VAD is ESP-SR's `vadnet1_medium` (packed into `srmodels.bin`, about 288 KB) rather than the WebRTC fallback.

Human acceptance on that image (SHA-256 `cc78a14a...`, 2026-11-02, every window opened only on the operator's "go"): with nothing playing, his speech produced 4.2 s of uplink (peak 107 LSB). Talking over the 10.7-second reply opened the uplink 3.0 s and 2.8 s into playback and the bench sent `tts.killed` on the first frame each time; the operator confirmed it stopped. The two captures show a voiced onset (peaks 90 to 227 LSB, ZCR about 0.07 to 0.2, sustained or rising over 0.3 to 1.1 s) and then the 9 to 19 LSB floor once playback stopped, unlike the 0.1 s spike-and-decay of the residual bursts measured before the fixes.

## Echo voice transport

The Muse overlay now publishes the AFE mono stream as 20 ms/640-byte QoS-1 16 kHz s16le frames on `echo/input/raw_pcm/mote`. That topic is not one Echo's daemon reads: it subscribes to `echo/input/raw_pcm` (legacy) or `echo/input/pcm_stamped` (EPC1 frames, preferred since T-4936), and neither carries a device or capture-context id, so routing the Mote into Echo is open work (T-5852, T-5854). It subscribes to `echo/home/tap/tts_raw` for base64 16 kHz reply PCM and `echo/home/tap/tts` for `tts.killed`/barge-in, keeping capture and the MIC3 playback reference active while the speaker runs. A small VAD pre-roll/tail gate avoids clipping utterance boundaries. The included `tools/esp32/mote_mqtt_bench.py` is a one-client LAN test broker that records uplink WAV, sends an actual synthesized-voice sample, and can trigger playback with `SIGUSR1` for a coordinated human test.

The first bridge image exposed an internal-memory failure rather than a PSRAM shortage. The board still had megabytes of PSRAM, but the upstream unpaired Meta BLE setup service retained about 42 KiB of internal SRAM; MQTT startup left only 643 bytes and the LVGL visuals stalled. The corrected SSEED mode places the MQTT task stack and voice rings in PSRAM, fails bridge startup softly, and leaves Meta BLE setup off. MQTT subsequently connected to the hypervisor LAN bench and sustained QoS-1 uplink traffic without another reset; the operator confirmed the visuals were clean on that corrected mode. Disabling `MUSE_SSEED_VOICE` restores the upstream BLE boot path. That memory-fix image was 2,822,144 bytes, SHA-256 `c6096be60cf10d151e2a2394ef4e02d153a0ef6f984767fa3f9bd924d57bfb05`. The current candidate, with full-rate capture and the uplink gate, is SHA-256 `cc78a14a0e404c1dceb5ab2e4eda77118e9aaa1c5275aad89ff6e8de91d40be4` (application image); esptool hash-verified each physical write.

This is deliberately not Muse's built-in realtime-call service. The pinned upstream implementation resamples its microphone to 24 kHz PCM and sends base64 NDJSON over Meta HTTP/Noise; it is neither Opus nor usable without a Meta SDK token. Echo's live broker also intentionally rejects the hypervisor under the existing host allowlist (T-4431 evidence), so the LAN bench can validate the physical Mote but a real Echo round trip needs an approved broker/bridge route.

## Acceptance boundary and next gates

Passed: reproducible build, image/package integrity, recovery copy, physical flash, boot, PSRAM, USB console, board identification, visible display/UI, touch navigation, speaker playback, two-microphone capture, audio clocks, multiple saved Wi-Fi profiles and fallback, battery operation/gauge telemetry, visible screen sleep/wake, and full-duplex AEC with human barge-in on the local MQTT bench, which mirrors the firmware's topics rather than Echo's (T-5800 proved frame format, playback and `tts.killed`, not the ingress topic). BLE advertising passed on the upstream mode; SSEED voice mode intentionally leaves Meta BLE off for internal-memory headroom.

Not yet claimed:

1. Quantified microphone/acoustic quality beyond the functional checks.
2. Long-duration battery life, charging behavior and true low-power sleep (T-5782).
3. SDMMC card operation, IMU and RTC.
4. A real Echo broker round trip and end-to-end presence behavior; the local MQTT contract bench is not the production Echo service.

The next hardware gate after voice is SDMMC with a known-good card. The immediate voice gate is a real Echo broker/bridge route plus a production reply/barge-in pass. Do not treat Muse service pairing as the product transport; this build intentionally has no Meta SDK token.
