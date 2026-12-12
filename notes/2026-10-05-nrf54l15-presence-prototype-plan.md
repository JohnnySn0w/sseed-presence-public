# sseed-presence: nRF54L15 roll-our-own prototype, parts list and bring-up plan

Date: 2026-10-05
Author: agent_b (acct_research)
Follows: notes/2026-10-05-newer-ble-presence-hardware-options.md
Trigger: The operator: he is leaning toward rolling our own. Target spec: dual mic, a speaker, BLE 6, a dedicated accelerometer, and an ALS (VCNL4040, an old favourite). No display named. His stated worry is learning board-design basics without wrecking the design. Nothing is ordered here; purchasing is his call.

## Architecture

One nRF54L15 does everything: BLE 6.0 with Channel Sounding, two PDM MEMS mics on the PDM peripheral (stereo on one data line, L/R select), an I2S amp driving a small speaker, an accelerometer and the VCNL4040 on I2C. There is no co-processor, because there is no display.

Voice path: the nRF54L15 has no audio PLL, so Nordic does not recommend it for standard LE Audio. The plan is a mono 16 kHz voice stream over a custom GATT link, LC3- or Opus-compressed, between the device and a host bridge persona. That is enough for speech. If standard LE Audio interop is ever needed, the nRF5340 is the fallback chip.

## Phase 0: breadboard prototype (about $40, no PCB)

- Seeed XIAO nRF54L15 Sense ($15.99). It already carries a PDM mic and a 6-axis IMU, and adds 16 GPIOs, 256KB SRAM, 1.5MB NVM and LiPo pads with USB-C charging. It runs nRF Connect SDK/Zephyr, and its schematics and KiCad files are open.
- A second PDM MEMS mic breakout, wired as the R channel on the shared PDM clock and data lines.
- A MAX98357A I2S amp breakout and a small 4 to 8 ohm speaker.
- A VCNL4040 breakout (ALS plus proximity, I2C).
- A dedicated accelerometer breakout (LIS2DW12 for ultra-low-power wake-on-motion, or BMI270) if the onboard IMU proves insufficient.
- A small LiPo.

Pin budget to confirm against the XIAO pinout before buying anything: I2S needs about three pins, I2C two, PDM two (likely already wired to the onboard mic), plus one or two interrupt lines.

## Phase 1: carrier PCB (about $20 for 5, 2-layer)

The XIAO is soldered down by its castellated edges onto a simple 2-layer carrier that holds the second mic, the amp, the VCNL4040 and the accelerometer, with test points everywhere and 0-ohm jumpers on the shared buses. The carrier has no RF, no power design and no fine-pitch parts. It is the learning board for KiCad and the JLC fab flow.

## Phase 2: integrated board (only after Phase 1 works)

This is a bare nRF54L15 module design derived from Seeed's open XIAO KiCad files, with parts for about $25 to $35 a unit.

## Firmware bring-up order (Zephyr / nRF Connect SDK)

1. Blinky plus a BLE advertiser.
2. I2C sensors: VCNL4040 ALS and proximity, plus the accelerometer with a wake-on-motion interrupt.
3. Dual-mic PDM capture to a buffer, checking both channels and the level.
4. I2S playback of a PCM clip through the MAX98357A.
5. A GATT voice uplink (mic to LC3 or Opus to host) and downlink (host TTS to speaker).
6. Channel Sounding ranging against a second nRF54L15, the sseed-presence "near" signal.
7. Power: sleep current with wake-on-motion and wake-on-proximity.

## De-risking the board design

- Copy reference circuits (Seeed's XIAO schematics and each sensor's datasheet application circuit) rather than improvising.
- Run KiCad ERC and DRC, then JLC's DFM check, then an agent_b review pass using kicad-cli netlist and footprint checks. That pass looks for flipped or mismatched footprints, pinout errors, missing pull-ups, missing decoupling, I2C address clashes and missing test points.

## Superseded in part (2026-10-05)

The design now lives in `presence-node/`. The operator dropped wake-on-motion: a worn device moves constantly, so the accelerometer is for steps and intentional taps instead. Gating and wake now come from the microphone's acoustic activity detect (T5838) plus on-device VAD. Bring-up step 7 should read "wake-on-sound and wake-on-proximity".
