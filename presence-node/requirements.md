# presence-node requirements (draft, 2026-10-05)

Source: The operator. Where this file adds reasoning or numbers of its own, they are marked as estimates.

## What it is

The node is a small worn device that hears its wearer, answers through its own speaker, and feels like a phone assistant: a quick "heartbeat" reaction when spoken to. It is not a music player and has no screen.

## Functional requirements

Audio in. Two MEMS microphones (two for beamforming and noise rejection). Capture is 16 kHz mono after processing, the fidelity most STT models expect, so higher input fidelity is wasted. Listening is low-grade and constant, but audio leaves the device only when on-device voice activity detection (VAD), and where needed echo cancellation (AEC), lets it through. Raw ambient audio is never streamed continuously.

Responsiveness. The node gives a phone-like acknowledgement (a chirp or short earcon) as soon as it detects it is being addressed, before any server round trip. Speech synthesis is expensive, so the acknowledgement is local and the real reply comes later. A local wake word is the stretch version of the trigger.

Audio out. A speaker for bridge-persona speech. Output quality matters more than input quality, especially at higher volume: choose an amp and driver that stay clean near full gain, and a downlink sample rate above 16 kHz (24 kHz is a reasonable target) if the link budget allows.

Radio. The highest BLE version available, which today is BLE 6.0. Channel Sounding ranging is a bonus, not a requirement.

Backhaul. The preferred path is BLE to the wearer's phone, which relays to SSEED over its own connection. Wi-Fi-only backhaul is acceptable but second choice. The nRF54L15 has no Wi-Fi, so Wi-Fi would mean adding a companion chip such as Nordic's nRF7002, at a cost in power, size and BOM. The design assumes BLE-only.

Motion. A dedicated accelerometer for step counting and intentional interactions such as a tap or double-tap. Wake-on-motion is explicitly out: a worn device moves constantly, so motion wake would keep it awake.

Light. An ambient light sensor, the VCNL4040 (the operator's preference), which also gives proximity. Possible uses are pocket detection (dark plus near means suppress the speaker) and on-body detection.

Power. A small LiPo, USB-C charging, and all-day or longer battery life with continuous listening.

## Why the nRF54L15

It does BLE 6.0 with Channel Sounding, has a PDM interface that takes two mics on one data line, has I2S for the amp, and its Cortex-M33 at 128 MHz has room for VAD, AEC, an LC3 or Opus encoder and a small wake-word model. The tradeoff, covered in the background notes, is that it has no audio PLL. That rules out standards-compliant LE Audio streaming but is fine for a custom GATT voice link carrying 16 kHz mono speech. If LE Audio interop ever becomes a requirement, the nRF5340 is the fallback chip.

## Always-listening power (estimate, to verify on hardware)

The microphone does the first stage of gating. The TDK T5838 has hardware Acoustic Activity Detect at about 20 µA (vendor figure), so in quiet periods one mic sits in AAD and the SoC sleeps. On activity the SoC wakes, brings up both mics (about 130 to 330 µA each by mode), and runs VAD, then the wake word or the addressed-speech check.

Idle (one mic in AAD, SoC asleep, accelerometer in low-power step mode, ALS duty-cycled, PMIC quiescent) is roughly 30 to 80 µA in total. Active capture and streaming (two mics, encoding, BLE at about 32 kbps) is roughly 5 to 10 mA. On a 400 mAh cell that works out to days of mostly-idle wear, or about 40 to 80 hours of continuous streaming. These are back-of-envelope figures, and bring-up step 7 measures them.

## Backhaul data rate (estimate)

At 16 kHz mono, LC3 or Opus runs at 16 to 32 kbps, well inside BLE 2M PHY throughput even with phone-side connection-interval limits. The downlink at 24 kHz is about 32 to 48 kbps, which is also comfortable. VAD gating keeps the duty cycle low.

## Open questions

1. Phone side: a dedicated Android app or a background service in an existing SSEED app. iOS background BLE limits would need checking before it is supported.
2. Whether AEC is needed at the start. If the node never listens while it speaks (half-duplex), AEC can wait.
3. Where speech synthesis runs (host or cloud) and its cost, given the operator's note that voice synth is pricey.
4. Form factor (clip, pendant or wristband), which drives speaker size, cell size and the case.
