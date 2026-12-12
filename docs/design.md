# sseed-presence node: design

Status: draft, started 2026-10-09 from the operator's direction. Hardware selected 2026-10-14: Waveshare ESP32-S3-Touch-LCD-1.85B, ordered by the operator. This is the anchor document. Goals sit at the top. Hardware requirements are derived from the goals, and each one names the goal it serves. Firmware architecture follows the hardware decision. When a goal changes, the requirements below it are re-derived instead of patched.

**Working codename: Mote** (2026-11-01). It names this physical ESP32 presence node, not the wider SSEED Presence project or its protocol. The codename is intentionally reversible until product naming matters.

## 1. Goals

A presence node is a small device that lets an SSEED persona be *somewhere*. The persona shows its state on the node, speaks through it, and hears the people around it, all without anyone opening a screen or typing a command. The first target is a proof of concept for one bridge persona emoting across an SSEED instance. The bar is a working end-to-end demo, polished only where that is cheap.

**G1. Emote display.** The persona's state shows as a visual on the node. Swapping between emotes must feel instant: either a preloaded set with fast slot swaps, or a live upload fast enough to pass for one.

**G2. Voice out.** The persona speaks through the node's speaker with low latency, as a track independent of the display. Audio efficiency matters, so the voice travels in an efficient codec over whatever data link is up. Classic Bluetooth audio (A2DP) is explicitly not a goal.

**G3. Voice in, held locally.** The node keeps at least about a day of everything its microphones hear that contains human speech. Recording is gated on voice activity, not continuous. This store is what makes the node useful away from a reliable connection.

**G4. Voice in, gated for streaming.** An edge model on the node decides, reliably, whether speech it heard qualifies to stream out for processing now. Only qualifying speech leaves live. Everything else waits in the G3 store.

**G5. Connection-agnostic.** The node works over whatever backhaul is available, such as known Wi-Fi networks or a phone hotspot, and later possibly cellular, and moves between them without anyone noticing. A direct cellular link is not a goal yet, not even a nice-to-have.

Nice-to-haves, proposed and not yet ratified: physical touch or buttons to react, all-day battery, and independence from a paired phone.

## 2. Hardware requirements

Each requirement is derived from the goals above. The numbers are planning figures, not measurements.

**Display (G1).** A round panel at roughly 360 px or more, driven from a frame buffer the MCU can redraw quickly. That means a QSPI or parallel panel with enough PSRAM for at least one full frame. There must also be room to hold a preloaded emote set locally.

**Speaker and codec (G2).** An I2S codec and an amplified speaker loud enough to hear across a desk. The MCU must decode a speech codec such as Opus in real time alongside the display.

**Microphones (G3, G4).** An array of two to four microphones at 16 kHz and 16-bit per mic. 16 kHz is the de facto input rate for ASR, VAD and wake-word models, and covers speech up to 8 kHz. The array exists for beamforming, which steers toward the talker and rejects room noise, and for direction-of-arrival. Two mics give modest gains and a left-right sense. Four give real noise rejection and a full bearing. The audio front end needs echo cancellation, so the node does not hear itself speak (G2 and G3 together).

**Local storage (G3).** Raw 16-bit audio is 32 KB/s per mic, so two mics are about 230 MB per hour and four about 460 MB per hour. Lossless compression roughly halves that. A day with about four hours of speech comes to 1-2 GB raw. The worst case, four mics recording raw through sixteen waking hours, is about 7.5 GB. On-board flash cannot hold this at any rate, so **removable storage (microSD) is a hard requirement**. A 32 GB card covers several days. If direction-finding or re-beamforming from stored audio is ever wanted, storage stays raw or lossless, because lossy codecs damage the inter-channel timing. Otherwise a single cleaned channel in Opus is enough, at about 7 MB per hour.

**Edge compute (G4).** Enough DSP and memory to run, continuously, a voice front end (AEC, noise suppression, beamforming), voice-activity detection, and a small classifier that decides what qualifies to stream. A wake word is the floor, and "qualifies" beyond a wake word is a custom model still to be designed. This must run alongside the display and audio playback.

**AEC and VAD in firmware, preferably at chip level (the operator).** There are two tiers:
- **(a) On the main SoC.** On an ESP32-S3, Espressif ESP-SR's AFE runs AEC, noise suppression, beamforming and VAD on the S3's vector-capable cores. AEC needs the speaker signal looped back into the ADC as a reference: the Waveshare board's "echo cancellation circuitry", with an ES7210 reference channel assumed. One board, but it shares CPU with the display and Opus.
- **(b) A dedicated voice processor.** The XMOS XVF3800, sold as the Seeed reSpeaker Flex XVF3800 with a XIAO ESP32S3 (about $60-65, circular or linear 4-mic), does AEC, beamforming, noise suppression, AGC and DoA in its own silicon. It hands clean audio to the ESP32 over I2S or USB, and the ESP32 only runs VAD, storage and transport. It has no display, so it would pair with a display board.

The PoC starts on (a) and measures CPU headroom and AEC quality, moving to (b) if either falls short. Whether the XVF3800 exposes a usable VAD flag is unverified.

**Radios (G5).** Wi-Fi as the primary backhaul. 2.4 GHz is acceptable, which means phone hotspots must be set to 2.4 GHz. BLE for setup, control and a low-bandwidth phone link. No classic Bluetooth needed.

**Power.** A Li-ion battery with charging and a fuel gauge. The run-time target is open until the all-day nice-to-have is ratified.

### Hardware selection (2026-10-14)

The decision and current comparison are in [the 1.85B vs VoCat decision note](../notes/2026-10-14-presence-badge-decision-waveshare-1.85b-vocat.md). The earlier [1.75C vs reSpeaker Clip comparison](../notes/2026-10-09-presence-poc-candidates-waveshare-vs-respeaker-clip.md) is historical research, not the current purchase recommendation.

The **Waveshare ESP32-S3-Touch-LCD-1.85B is selected and ordered**. It is a 61.6 mm round, 14.6 mm thick CNC-aluminum badge with an ESP32-S3R8, 8 MB PSRAM, 16 MB flash, 360x360 QSPI touch LCD, dual microphones through an ES7210 ADC, ES8311 playback codec plus speaker/amp path, QMI8658 IMU, BQ27220 battery gauge, 3.7 V MX1.25 battery connector, Wi-Fi, BLE 5 and a **4-bit SDMMC microSD/TF slot**. “TF” is the older name for microSD; this clears G3 rather than repeating the 1.75C's storage failure. A full RGB565 frame is about 253 KiB, so 8 MB PSRAM is a credible PoC budget, but P2 must measure whole-workload headroom rather than infer it from capacity.

The Waveshare factory examples cover the peripherals, and `xiaozhi-esp32` now has an explicit `waveshare/esp32-s3-touch-lcd-1.85b` board profile. That is useful bring-up code, not the SSEED firmware architecture.

An additional implementation reference is [Meta's Muse Gadget SDK](../notes/2026-10-31-meta-muse-gadget-sdk.md), cloned separately on 2026-10-31. Its reviewed board support includes the related 1.85C, not a verified 1.85B port; compare hardware before reuse. Its display/audio and power diagnostics are relevant to P0-P2, while the SSEED/echo contracts below remain the design target.

The linked parity review confirms shared display/audio buses but mandatory B-specific reset, amplifier and battery handling. The B Rev1.1 schematic and vendor voice source expose ES7210 MIC3 as an analog DAC reference with four-slot capture; Muse's selected C path uses one microphone slot without that reference. The physical reference route is now documented, while its measured AEC performance remains a P2 gate.

The **ESP-VoCat** is the runner-up. It has the same 1.85-inch 360x360 ST77916 LCD class, 16 MB PSRAM, a 700 mAh battery, microSD, a 3 W speaker and stronger first-party Espressif BSP/Brookesia support. Its desktop head/body package is awkward as a smooth wearable badge. Its rotating base is therefore parked as inspiration for a future SSEED hardware platform, not work for this PoC.

Two older candidates remain correctly rejected: the **1.75C** metal badge has no microSD slot, while the **reSpeaker Clip** has no useful emote display or speaker. The plain 1.75-inch AMOLED remains technically capable, but its board-style package loses the wearability advantage that selected the 1.85B.

Open on hardware: actual speaker loudness; battery runtime; CPU and 8 MB PSRAM headroom under simultaneous display, Opus and ESP-SR load; and the AEC reference path. Waveshare calls the ES7210 an “echo cancellation chip,” but it is an ADC: P0/P2 must prove that the board and firmware provide a clean speaker-reference channel and working AEC. Do not treat the marketing label as that proof.

## Phases (drafted by agent_b 2026-10-09 from the operator; accepted by the operator)

Each phase ends on something demonstrable, and each depends only on the phases before it.

**P0. Bring-up.** The Waveshare ESP32-S3-Touch-LCD-1.85B is ordered. Before arrival, stage ESP-IDF, the Waveshare examples and the xiaozhi 1.85B board profile. Have a data-capable USB-C cable, a 32 GB microSD card, and—unless the ordered SKU includes it—a 3.7 V MX1.25 2-pin battery whose polarity has been checked rather than inferred from the connector. On hardware, prove the panel, touch, codec playback, speaker, both microphones, 4-bit SDMMC card access, battery gauge/charging, Wi-Fi and BLE one at a time. Exit: a test app that exercises each part and a measured idle/display/audio power baseline.

**P1. Presence out (G1, G2).**
- Preload an emote set to flash or SD and swap slots on command; measure the swap latency.
- Play echo's TTS: subscribe to `echo/<ctx>/tap/tts_raw`, decode base64 PCM and stream it to the speaker, honouring tts.killed for barge-in.
- For the PoC, reach the broker through a tunnel or bridge.
Exit: a persona emotes and speaks on the badge.

**P2. Voice front end on-chip (G4 floor).** Run ESP-SR AFE (AEC with the speaker loopback, noise suppression, beamforming to mono) plus VAD tuned to echo's Silero settings. Measure CPU headroom alongside P1's display and audio, and AEC quality while the badge is talking. **Decision gate:** stay on-chip, or move the front end to the XMOS XVF3800.

**P3. Store and stream (G3, G4).**
- Write VAD-positive speech to microSD, keeping at least a day. Choose raw/FLAC versus a single Opus channel per the DoA question.
- When online, publish cleaned speech to `echo/input/raw_pcm` (16 kHz mono s16le, 20 ms frames).
Exit: talk to the badge and echo answers through it.

**P4. Any connection (G5).** Add the pluggable transport: a list of known networks plus a phone-hotspot fallback, draining the store after a gap. Exit: walk out of Wi-Fi range and back, and nothing is lost.

**P5. First-class echo node.** On echo's side, a per-device capture_context, broker auth and remote reachability (ADR-225). File this as a ticket to agent_d when P3 is near. Exit: the badge is a named echo satellite, not a tunnelled stand-in.

**Later.** The XVF3800 front end if the P2 gate fails, a four-mic array, cellular, and a privacy re-scope if the users or the purpose change.

## 3. Firmware architecture (hardware selected; implementation not yet designed)

Not yet designed. The principles already fixed:

- **Pluggable transport.** All backhauls (Wi-Fi network list, phone hotspot, later cellular) sit behind one transport layer and swap without the rest of the firmware knowing. The G3 store absorbs every gap, and the uplink drains it when a link returns.
- **Independent tracks.** Display (G1), voice out (G2) and voice in (G3, G4) run as separate pipelines. A stall in one never blocks the others.
- **Credentials on-device only.** Wi-Fi credentials live in encrypted on-device storage and never in a repository.

## 4. Decisions and open questions

**Recording and privacy (the operator).** The node is operated by the operator, for himself, in a single-party-consent state. The data is not sold or shared. Recording speech under G3 is accepted on that basis for now. A later change of scope (other users, other jurisdictions, any commercial use) reopens this, and the README's older "no captured stream" input sketch is superseded for this use.

**What qualifies for G4 (the operator).** Defer to how echo-prismatic decides what to act on, because the node is meant to tie into echo. Per agent_d (section 5), echo's edge gate is VAD plus echo cancellation, with no wake word by design. Addressing is decided server-side. So G4 is VAD plus AEC on the node, not an addressing model.

**G3 retention (the operator).** "About a day" is a **minimum**: the store holds at least a day and may hold more. Pruning beyond that is a later decision.

## 5. Tie-in to echo-prismatic

Source: reconciled 2026-11-27 against ratified echo-prismatic ADR-251/253 and the landed Echo/Mote implementations. ADR numbers and `echo-prismatic/...` citations refer to the echo repo.

**How echo decides what to act on.** Echo deliberately has **no wake word**: no code path may make an address token a precondition (spec conformance test), and "Echo" is only an STT vocabulary bias. The only gates before STT are **Silero VAD** (ADR-209; threshold 0.5, 250 ms minimum speech, 500 ms silence) and **edge-local echo cancellation** on the capture device, which uses the device's own playback as the reference (ADR-229, ADR-232). Everything after that is server-side:
- STT diarization and speaker identification against enrolled voices.
- A self-echo guard that drops transcripts overlapping Echo's recent replies (ADR-233).
- Identify-then-authorize, where unknown speakers get a guest tier (ADR-237) and enrollment is voice-initiated (ADR-226).
- An LLM address gate that detects device-directed speech (ADR-236, 241, 244, 245).
- A full classify that drops anything with nothing to do or say. Speaking is a deliberate tool call (ADR-213).

**What this means for G4.** Because the node mirrors echo, its edge gate is **VAD plus AEC, not an addressing model**. The node streams VAD-positive, echo-cancelled speech whenever a backhaul is up and stores it locally (G3). When no backhaul is up, the G3 store holds it for later upload. Addressing, identity and actionability stay server-side, where echo already decides them. This makes G4 a solved, small problem on the ESP32-S3: ESP-SR's AFE (AEC, noise suppression, beamforming) plus a VAD tuned to echo's Silero parameters. The node beamforms its array down to the **mono** stream echo expects.

**Voice in contract (ADR-251/253, as built).**
- A provisioned Mote authenticates as its own device principal (`dev-<slug>`) and publishes EPC1-stamped 16 kHz mono s16le to `echo/<device-principal>/input/pcm_stamped`; its playback and progress topics use the same principal namespace. The firmware derives those topic strings from the provisioned username (`firmware/muse-185b/muse_sseed_voice.c:2184`).
- Username plus per-device secret activates the provisioned path, and the firmware can store a broker CA for `mqtts://` verification (`firmware/muse-185b/muse_sseed_voice.c:2175`, `firmware/muse-185b/muse_sseed_voice.c:2184`, `firmware/muse-185b/muse_sseed_voice.c:2498`). An approved deployment must provision `mqtts://` plus its CA and enforce ADR-251's rule that every listener beyond loopback uses TLS; the firmware still accepts `mqtt://`, so this is a deployment/broker gate rather than a firmware invariant.
- Echo subscribes to `echo/+/input/pcm_stamped`, but ingests only principals present in its device registry. Each registered principal maps to its current `capture_context_id` (a room or `mobile`); unregistered devices and non-device principals are inert (`echo-prismatic/crates/echo-adapter-mqtt-audio-source/src/registry.rs:1`, `echo-prismatic/crates/echo-adapter-mqtt-audio-source/src/registry.rs:218`).
- EPC1 carries the capture clock and sequence information; device identity comes from the authenticated principal/topic rather than the audio payload. Speechmatics remains the wired STT backend.
- Migration remains explicit: an unprovisioned Mote keeps the old LAN bridge and shared topics, and Echo keeps the unscoped raw/stamped inputs while legacy publishers remain (`firmware/muse-185b/muse_sseed_voice.c:2194`; `echo-prismatic/crates/echo-adapter-mqtt-audio-source/src/registry.rs:218`). This compatibility path is not the target security model.

**Voice out contract (G2).**
- A provisioned device subscribes only to its own `echo/<device-principal>/tap/tts_raw`, `.../tts_raw_eos`, and `.../tts` topics, and publishes acknowledgements on its own `.../tts_progress` topic (`firmware/muse-185b/muse_sseed_voice.c:2188`, `firmware/muse-185b/muse_sseed_voice.c:2363`, `firmware/muse-185b/muse_sseed_voice.c:2456`). The daemon also retains context taps for non-device consumers during migration.
- The `tts_raw` topic (QoS 0) carries JSON chunks. Each has an envelope (correlation_id, capture_context_id) and data: voice, sample_rate 16000, sample_count, chunk_index, start_sample, is_final, and pcm as base64 s16le mono.
- Full streaming chunks carry 6400 PCM bytes (about 200 ms); a final remainder may be smaller, and messages can reach about 100 KB (the broker max packet is 4 MB).
- Batch TTS completes with `is_final: true` on its single `tts_raw` chunk and emits no EOS topic. Streaming chunks carry `is_final: false` and finish with one separate, audio-free QoS-1 `.../tap/tts_raw_eos` marker (`echo-prismatic/crates/echo-adapter-speechmatics-tts/src/lib.rs:595`, `echo-prismatic/crates/echo-adapter-speechmatics-tts/src/lib.rs:670`).
- Lifecycle events (tts.started, tts.completed, tts.killed) go on `.../tap/tts`.
- Barge-in: the renderer stops on tts.killed and acks on `.../tap/tts_progress` (ADR-239).
- On the node, the ESP32 MQTT client's receive buffer must be sized for these messages.
- The AEC reference is this same playback stream.

**Edge devices in echo today.** The Mote firmware and Echo's multi-device ingest are built. Device identity and authorization are keyed by the stable `dev-<slug>` principal; capture context is a changeable registry label, not a security boundary (`echo-prismatic/crates/echo-adapter-mqtt-audio-source/src/registry.rs:1`). Echo gives each registered device its own input pipeline, so N>1 no longer shares one default stream (`echo-prismatic/crates/echo-adapter-mqtt-audio-source/src/lib.rs:278`). ADR-229 still positions echo-edge-audio as the shared AEC path for future satellites.

**Remaining deployment work.** The old bridge/no-auth path is migration-only. A real deployment still has to provision the device in Echo's registry and broker, install its secret and CA, and expose an approved TLS listener under ADR-251's network and operator gates. Mutual TLS and automatic room assignment remain later upgrades; neither changes the device principal or topic shape.

**Unverified (agent_d).** The live echo-demo.toml was not read, and whether the live edge publishes continuously or gates locally is unknown. ADR-229 implies continuous publishing after AEC.
