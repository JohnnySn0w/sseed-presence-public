# sseed-presence-public

> **Repository description:** `<placeholder: owner to supply>`
> **Icon:** `<placeholder: owner to supply>`

A public snapshot of SSEED's presence-layer research and tooling: hardware reverse-engineering notes, host tools, the Mote ESP32 firmware overlay, an emitter and Car Thing web apps. It is published as a single fresh-history commit; see `LICENSE` (MIT) and `THIRD_PARTY_NOTICES.md` for licences.

**Firmware images are not included.** The firmware tools (JieLi, Colmi, MoniCard, H01 and similar) work on firmware you supply yourself: dump your own device or obtain images from the vendor. Supply your own firmware.

---


SSEED's rich-presence layer — hardware research, protocol notes, and (eventually) driver code for the ambient/emote/status surface of the SSEED distributed system.

**Current ESP32 bring-up — Mote, 2026-11-01:** [Physical build/flash/runtime record and next gates](notes/2026-11-01-mote-p0-hardware-bringup.md). Factory backup was read twice and duplicated; the independent smoke image and dedicated Muse B image both build, flash and boot on the physical 1.85B. Display, touch, speaker, both microphones, Wi-Fi, battery operation and the full-duplex AEC with human barge-in now pass on the local MQTT bench (T-5800). As of 2026-11-02 the BOOT button toggles sleep on a tap and is push-to-talk on a hold, with Auto/Live/Capture uplink modes (T-5855, bench-verified, awaiting the operator's hands-on check). All-day capture is built (T-5856, 2026-11-03): on battery the Mote records raw stereo MIC1+MIC2 at 16 kHz to microSD (`S#####.RAW`, never echo-cancelled) at a measured 87 mA, with the unused codec paths down while nothing plays and low-battery chirps at 10% and 5%. The real-Echo topic correction is built, while its network relay remains open (T-5852). Retained RTC timestamps and the accelerometer-only tilt face are built and host-tested, awaiting physical acceptance (T-6184, T-6185). Deep-sleep characterization found a 4.8 mA board floor with the codecs down, and the gauge is corrected to the installed cell's 500 mAh capacity (T-5782).

## Start here (agents and humans): where each topic's canonical doc lives

Read the linked doc before working a topic; don't re-derive from upstream tool docs.

- **Current ESP32/Muse session handoff (start here to resume):** the [Mote all-day capture power plan](notes/2026-11-02-mote-all-day-capture-power-plan.md), which also records the two battery hangs found and fixed on 2026-11-02/03 (an ESP-IDF SDMMC vs GPIO-wakeup spinlock deadlock, and an esp_lvgl_adapter pause race that left the screen unable to wake), the per-chip power sweeps and the slim stereo capture build, the recording format, the bench console commands, and how to read a crash dump back. Summarize a power sweep with `tools/esp32/mote_gauge_sweep.py`. Before adding a task that touches a shared peripheral or any unbounded wait, read [docs/esp32-concurrency-lessons.md](docs/esp32-concurrency-lessons.md). The [2026-11-01 hardware bring-up](notes/2026-11-01-mote-p0-hardware-bringup.md) and [2026-10-31 record](notes/2026-10-31-esp32s3-185b-progress.md) are retained as history.
- **Presence node design (goals, then hardware requirements, then firmware architecture): the anchor doc.** [docs/design.md](docs/design.md).
- **ESP32 build, artifact packaging and native USB workflow:** [docs/esp32-buildflow.md](docs/esp32-buildflow.md).
- **Mote avatar, front-page settings and Bluetooth boot-loop recovery:** [current implementation and validation](notes/2026-11-12-mote-cc-avatar-todo.md).
- **Meta Muse Gadget SDK (separate checkout, ESP32 implementation reference and 1.85C/1.85B compatibility caveat):** [review note](notes/2026-10-31-meta-muse-gadget-sdk.md).
- **JieLi badges: download (UBOOT) mode, dumps, wired recovery.** Entry is the **USB_KEY handshake**: `0x16EF` bit-banged on D+/D- at power-on until the chip ACKs, which is what JieLi's paid "Forced Download Tool" dongle does. Canonical doc: the START HERE block of [notes/2026-09-21-badge-hacking-runbook.md](notes/2026-09-21-badge-hacking-runbook.md). Our dongle is [tools/jl-handshaker/](tools/jl-handshaker/) (Pico 2). The dumper is ElectronicCats' BR35 fork of jl-uboot-tool (pinned `ef77f9c`, staged on the laptop at `C:\Users\<user>\jl-uboot-tool`); in UBOOT the chip enumerates as USB `4c4a:2942`, "BR35UBOOT1.00".
- **Presence PoC hardware decision (Waveshare ESP32-S3-Touch-LCD-1.85B, ordered 2026-10-14):** [notes/2026-10-14-presence-badge-decision-waveshare-1.85b-vocat.md](notes/2026-10-14-presence-badge-decision-waveshare-1.85b-vocat.md). The earlier 1.75C vs reSpeaker Clip comparison is retained as [historical candidate research](notes/2026-10-09-presence-poc-candidates-waveshare-vs-respeaker-clip.md).
- **RE bench: plan of attack and itemized costs:** [notes/2026-10-07-re-bench-plan.md](notes/2026-10-07-re-bench-plan.md).
- **Per-unit backup state, before any flash:** [notes/2026-10-07-device-dump-checklist.md](notes/2026-10-07-device-dump-checklist.md).
- **H01 custom firmware (build on the build host, OTA, current state):** [notes/2026-10-02-h01-cfw-progress.md](notes/2026-10-02-h01-cfw-progress.md).
- **R09 big-data requests on firmware 3.10.21 (sleep/SpO2/temp as QRing requests them):** [notes/2026-10-08-r09-qring-bigdata-request-map.md](notes/2026-10-08-r09-qring-bigdata-request-map.md).
- **Colmi R09 ring (pipeline, laptop poller, DFU flash, post-flash settings):** [tools/colmi/README.md](tools/colmi/README.md), `tools/r09_dfu_flash.py` (docstring), [notes/2026-09-22-r09-sha-cracked-custom-image-recipe.md](notes/2026-09-22-r09-sha-cracked-custom-image-recipe.md) (Post-flash).

**Status: research repo.** Currently a dumping ground for candidate devices, BLE-protocol observations, and design-surface sketches. As candidates converge and a design lands, this becomes the development repo for the presence-driver stack. Long-term: fold back into the germination engine as one of the shippable substrates.

**H01 progress — 2026-10-02:** stock and CFW boot/display plus laptop BLE mouse
are working. Native CFW OTA succeeded after correcting the loader bundle.
v6 adds a Settings/Update home and maps the measured grounded Back button,
retaining touch rotation, power-key navigation and key diagnostics.
Physical Back is confirmed working on v6; other input validation is pending.
Screen-sleep work resumed at the operator's request: v7 adds 30-second idle and
Power-hold sleep with button wake; the operator confirmed the sleep/wake checks work. Ordinary CPU
sleep candidate v9 is built and packaged, awaiting device readiness and testing.
v8 remains installed; the operator reports its panel sleep/wake works. See the [current H01 progress and handoff record](notes/2026-10-02-h01-cfw-progress.md)
for tested results, package hashes, remaining work and recovery limitations.

## Current priorities (updated by the operator, 2026-10-14)

1. **ESP32-S3 presence badge — TOP PRIORITY, HARDWARE ORDERED.** The operator bought the Waveshare ESP32-S3-Touch-LCD-1.85B on 2026-10-14. It is the selected P0-P5 PoC surface because the CNC badge package includes the display, speaker/audio path, dual microphones, battery management and a 4-bit SDMMC microSD/TF slot. Start with the [design phases](docs/design.md) when it arrives; the [decision note](notes/2026-10-14-presence-badge-decision-waveshare-1.85b-vocat.md) records the exact hardware facts, risks and accessories.
2. **JieLi badge work — REFERENCE / RECOVERY TRACK.** The AC707N/BR35 work and tooling remain valuable, but the sealed-badge reverse-engineering path is no longer the primary presence PoC route. Preserve the dumps, recovery path and CFW work; resume when it adds a capability the open ESP32-S3 surface does not.
3. **Ring (Colmi R09) — PAUSED.** The raw-PPG CFW is flashed and working (HR reads fine); "good enough for now" (the operator). The pre-flash safety gate (T-3948) is on hold and no sacrificial-unit purchase is pending. Resume only on the operator's call.
4. **MoniCard — PAUSED (the operator).** Stock BLE can set the card text and push/cycle images, but there is no jump-to-image and each swap is a ~3s upload, so it is not viable for real-world use. The CFW path is secure-boot-walled. Tooling is preserved under [`tools/monicard/`](tools/monicard/).

Device detail is in the sections below.

## What "rich presence" means here

Ambient input + output surfaces that let SSEED emit its state into the physical world and pick up user state from it — without requiring the user to open a screen or type a command. Two directions:

- **Output — status/emote display.** SSEED events (arc milestones, worker state, presence of a persona in a room) drive a visual (or auditory) change on a device the user glances at or hears passively. Analog: rich Discord/Slack presence, but a physical thing.
- **Input — ambient presence detection.** Multi-room mic arrays or similar sensors pick up who is where, direction-of-arrival, voice-activity, without full transcription. Feeds SSEED's identity/location awareness without a captured stream.

## PoC goal (set by the operator, 2026-09-29)

Concrete near-term target for the badge as SSEED's presence surface, driving a **bridge persona** that emotes across an SSEED instance:

- **Fast emote display.** Either preload a set of emotes onto the badge and swap the displayed slot very quickly, or live-upload an emote quickly. Whichever lands, keep latency low enough to feel like real-time presence.
- **Voice out the speaker.** Stream synthesized voice to the device speaker with minimal latency, as a separate track from the display. Use an efficient codec (e.g. Opus) over the data backhaul. A2DP is not a goal (the operator: audio efficiency matters, and an A2DP focus isn't productive).
- **Bar is PoC-grade.** It does not have to be perfect; a working end-to-end demo is the goal. If it can be made genuinely good, better.

**Voice in (the operator).** Two separate objectives:

1. **Local speech store.** Until there's a direct cellular backhaul (not even a nice-to-have yet), the device stores at least about a day of every microphone capture that contains human speech. Recording is gated on voice activity, not continuous.
2. **On-device gate model.** An edge model the device can rely on to decide "human speech was heard; does it qualify to stream over the data backhaul for processing?" Only qualifying speech leaves the device live. The rest waits in the local store.

**Firmware design principle (the operator, for after the hardware is settled):** the backhaul is pluggable. Known Wi-Fi networks, a phone hotspot, and later cellular or anything else should swap seamlessly behind one transport layer, while the local speech store buffers across any gaps. Audio planning basis: 2-4 mic arrays at 16 kHz/16-bit per mic.

**Nice-to-haves (proposed by agent_b 2026-10-09, not yet ratified):** touch or buttons to react, all-day battery, and Wi-Fi so it doesn't depend on a phone.

These are the acceptance criteria the badge work aims at; the device and tier detail below is the how. Protocol progress toward the display push lives in [`notes/2026-09-29-h01-qix-image-push-protocol.md`](notes/2026-09-29-h01-qix-image-push-protocol.md).

## Candidate devices under evaluation

### Output — visual / emote display

**Leading candidate — JieLi AC707N/BR35 family (ZRun app ecosystem).** Round Bluetooth badge, 360x360 (some variants 384x384) IPS display cropped to circular. Sold under many names (E87, L8, N88, "LED Smart Badge", MRSV1-branded, others) at $10-30 on AliExpress — factory-direct pattern, exact SKU varies by reseller but the SoC and stock app are consistent. Chipset is JieLi/Jerry — AC707N is the core, with SKU variants like AC7074A5 and AC7076A.

Tooling maturity here goes WAY beyond BLE-CLI-on-stock-firmware:

- **[ElectronicCats/jieli-ble-badge-research](https://github.com/ElectronicCats/jieli-ble-badge-research)** — the crown jewel. Full **custom firmware** installable onto a sealed OEM badge **over BLE, no cable, no case-opening** by hijacking the ZRun app's OEM OTA path. Includes prebuilt custom firmware, `qix-ble` Python client, `jluboottool` dumper, `dump2ufw.py` repacker for restore. `OEM → custom` and `custom → custom` validated on hardware. MIT-licensed, actively developed (updated 2026-09-12). This is the leverage point — we can OWN the whole badge surface: custom BLE service, custom protocol, custom UI, custom fonts.
- **[jumpingmushroom/e87_badge](https://github.com/jumpingmushroom/e87_badge)** — Python CLI + Home Assistant integration for the stock ZRun protocol. Pip-installable. Commands: `discover`, `image`, `text`, `slideshow`, `gif`, `danmaku`. The HA integration is the fast path for SSEED-presence via existing HA infra (geo-hook arc runs on HA); use this to prove SSEED → HA → badge chain end-to-end before custom-firmware work.
- **[hybridherbst/web-bluetooth-e87](https://github.com/hybridherbst/web-bluetooth-e87)** — Web Bluetooth writer, 384x384 JPEG uploads. Confirms Jieli chipset lineage.
- **[DynamicDevices/lcd-badge-ble](https://github.com/DynamicDevices/lcd-badge-ble)** — Rust/bluer BLE protocol notes for DG01-style LCD badges (SuperBand/FitPro OEM); sibling ecosystem, useful for protocol overlap.
- Stock vendor app: **ZRun** (com.zijun.zrun). Not needed for SSEED — any of the above replaces it.

**USB-C recovery path:** JieLi provides the official "JL Forced Upgrade Tool" (USB DFU-style flasher) for AC707N/BR35 recovery if a unit ever bricks past BLE's reach. USB-C is the safety net; primary work happens over BLE.

**Design-surface implication for SSEED-presence:** three progression tiers, each unlocks the previous —
1. **Tier 1: stock firmware + CLI (jumpingmushroom/e87 or beamboxctl).** Prove SSEED → asset-map → CLI dispatch end-to-end. Fastest path to a working demo. No firmware risk.
2. **Tier 2: prebuilt custom firmware from ElectronicCats.** Own the BLE surface, custom UI. Same badge hardware, different control-plane semantics.
3. **Tier 3: purpose-built firmware.** SSEED-native protocol, no ZRun-app-compat overhead, embedded state renderer, audio-cue path if we cross to Beambox family / add DAC. Long-run co-design of firmware + driver.

**Parallel pickup — MoniCard family (SELECTED 2026-09-13 per the operator; full spec via the operator)** — 240x320 IPS 2.8" rectangular Bluetooth digital badge. **Multi-modal smart-badge platform, not "just NFC + rectangular"** — the earlier README framing was underselling it.

**On-hand evidence (2026-09-26):** MoniCard inventory, original photos, and translated manual (inventory not published) now records the Star-core Orange package and working stock BLE queries from `MoniCard-XXXX`. The supplied manual specifies approximately **98.7 × 52.2 × 10 mm**, **three rear buttons**, a **front colored-light area**, an **ambient-light sensor**, and vibration/buzzer alerts. These supersede conflicting dimensions/layout claims below. The following list preserves earlier family-level marketing research; LED count, accelerometer/gyro, NFC, display specs, and battery capacity are not yet verified for this unit.

Capabilities per the earlier spec + marketing cards:
- **Display:** 2.8" IPS 240×320, 43×57.6mm active area, 300 cd/m²
- **Construction:** 6.7mm thick (very thin, comparable to a traditional acrylic ID badge), aluminum-alloy back cover with sandblasted texture, premium hand-feel
- **BLE range:** <10m; **NFC comm distance:** ≤10mm (standard tap-range)
- **20 individually-addressable RGB LEDs — mounted on the BACK of the card** (ambient light spills behind the device rather than around a front bezel; pairs with the optional standing base for glow-through desktop aesthetic)
- **Motion / gesture sensing** (姿态感应) — accelerometer/gyro for tap/shake/tilt input
- **Notification beeper** (提示音) — audio-out for discrete events (not full-audio like H01 video-with-sound, but present)
- **Vibration motor** (震动) — haptic feedback
- **3 physical buttons** on the front (back / power / forward) — real input surface
- **Native "radar" / same-frequency peer detection** (雷达同频) — two MoniCards with the SAME programmed TAG come into proximity → automatically fires coordinated interactive animation + light effects on BOTH cards. Not just a raw ping; UX-choreographed at both endpoints. **Factory peer-detect primitive + coordinated-visuals primitive, zero SSEED code required.** Multi-card gameplay is factory-supported (支持多卡互动玩法), scales beyond pairs to groups.
- **"Same tag" appears to be a shared identifier** (probably a small NFC-tag or BLE broadcast key programmed at pairing) — cards with matching tags recognize each other; different-tag cards ignore. Perfect primitive for "all SSEED cards = same tag, coordinated presence display," plus per-domain sub-groups (agent_a-domain vs. agent_f-domain via different tags).
- **Vendor app is a WeChat 小程序 (mini-program), NOT a standalone iOS/Android app.** ⚠️ Cross-border friction point — WeChat mini-programs generally require a WeChat account + China-region registration. NOT a blocker for us since monicard-cli speaks BLE directly on stock firmware without any vendor-app dependency, but noteworthy if we ever want vendor-app baseline behavior for comparison.
- **Battery:** 3.7V 450mAh, 5-9h continuous (power-hungry vs. H01's 45h — trade for the LED array + motion sensor). Desk-mounted always-plugged-in works fine; wearable needs daily charge.
- **Colors:** Starlight Silver / Cherry Blossom Pink / Star-core Orange.

**Design surfaces MoniCard uniquely unlocks (beyond NFC):**
  - **Bidirectional input:** user taps/shakes MoniCard → gesture triggers SSEED state change. Neither H01 nor any of the ZRun-family units have accelerometer/gyro.
  - **Multi-channel notification:** SSEED emits event → MoniCard beeps + vibrates + swaps display + fires RGB pattern (four notification channels in one device).
  - **Peer-detect out of box:** the 雷达同频 feature is a proximity handshake without any SSEED-side implementation — badges "see" each other in the same room natively.
  - **Tap-to-swap state:** tap badge to phone or NFC-capable SSEED surface for presence-mode changes without BLE/CLI roundtrip.
  - **Tap-to-pair between badges:** MoniCard's stock business-card-exchange over NFC maps to SSEED node handshakes.
  - **Ambient NFC/RFID readers:** cheap ($5-20) desk-mounted readers can detect "badge in range" as a passive presence signal.
- [bmanturner/monicard-cli](https://github.com/bmanturner/monicard-cli) — Python BLE client, drives the stock firmware fully over BLE (upload images/GIFs, configure buzzer/vibration/carousel, list/delete received cards). No vendor app, no cloud.
- [Azsoft-jp/MCard-StarterKit](https://github.com/Azsoft-jp/MCard-StarterKit) — clean-room playground for protocol experiments, frame builder, emulator, transfer-time estimator.
- Sold factory-direct via AliExpress + rebadge storefronts (moderobot.com, monicard.store); no meaningfully "authorized" seller — pick by shipping/reviews and probe with `monicard discover` for BLE-fingerprint compatibility before bulk-ordering.

**Beambox H01 (bench candidate — later if speaker becomes load-bearing; NOT in the first purchase basket per the operator).** Round IPS badge at 360x360 raster. **Ecosystem-bridge device: H01's manual documents compatibility with BOTH the Beambox app AND the ZRun app.** Kept in the README because the load-bearing finding stays valid:
- Dual app-compat + 360x360 raster + round form factor is a strong signal that H01's underlying chipset is the JieLi AC707N/BR35 family (same as ZRun/E87 line). Beambox appears to be the Beambox-branded app-layer overlay on top of JieLi hardware, with ZRun kept as fallback compat. Confirms the "app compat = firmware config, not hardware boundary" theory.
- **Tooling coverage doubles as a consequence.** All THREE tiers potentially unlock on H01:
  - **Tier 1a — beamboxctl** ([YuzuZensai/beamboxctl](https://github.com/YuzuZensai/beamboxctl)): TypeScript/Node.js CLI targeting Beambox app-layer, "other Beambox e-Badge models may work" (untested-on-H01 but plausible).
  - **Tier 1b — jumpingmushroom/e87_badge**: Python CLI targeting ZRun protocol; likely works on H01 given the app-compat.
  - **Tier 2 + 3 — ElectronicCats/jieli-ble-badge-research custom firmware:** if H01's chipkey matches AC707N/BR35 family (verify on receipt), the CFW-over-BLE path is open.
- **H01 hardware advantages (why picked):** speaker (15s video with sound — first badge in this lineup with audio), 600mAh battery / ~45h dynamic (3× the ZRun/E87 line), USB-C, 7-color RGB ambient ring, ~58mm round metal chassis, magnetic + pin + lanyard mounts. NB: NO Wi-Fi confirmed (earlier draft asserted Wi-Fi — retracted 2026-09-13 per the operator; Nikko variant explicitly says "Wi-Fi: none," H01 spec card names only BT 5.4).
- **First-move probes on receipt:**
  - `python3 -m e87 discover` (jumpingmushroom, ZRun path)
  - `pnpm --dir beamboxctl start discover` (Beambox path)
  - Compare chipkey against `ElectronicCats/jieli-ble-badge-research` docs — if match, CFW-over-BLE unlocked.

**Wider circular-ebadge lineup — other vendors, no community tooling spotted:** AniPin (1.8" e-ink), SEEKINK Circular (1.69" e-ink IP67), Pintura Smart Badge. Each is its own vendor with its own BLE protocol; path to control is BLE reverse-engineering per vendor (nRF52840 sniffer + Wireshark + reconstruct frame semantics — cheap in the age of LLM assistance, but non-zero cost). Consider only if the form factor or spec is uniquely required; otherwise ZRun/E87 or Beambox/H01 is cheaper.

**Note on fragmentation.** One AliExpress reviewer reports owning 14 badges across 6 different apps — this is genuinely fragmented Chinese factory space, no single "authorized" brand. Standard vendors observed so far: ZRun (com.zijun.zrun) + Beambox (com.beambox) + MoniCard family + XBadge (Apple App Store); the other 2 unknown.

### Input — ambient / audio pickup

- **Seeed ReSpeaker series** (2/4/6-mic HATs for Pi, ReSpeaker Core v2 standalone, ReSpeaker Lite I2S/USB, MicArray v2.0). On-board DSP: beamforming, AEC, direction-of-arrival, VAD, noise suppression. Two SSEED angles: (a) hardware audio front-end for Echo (moves AEC into hardware, better far-field pickup, DoA speaker-localization "for free"); (b) multi-room mic nodes for presence detection via VAD without full transcription (privacy + cost gate).

### Input — wearable biosignal (smart ring)

**Leading candidate — Colmi R09 smart ring.** Only current Colmi ring with a body-temperature sensor per vendor's own product page — the load-bearing part for the ANS-proxy use case (skin-temp dynamics as proxy for sympathetic/parasympathetic tone, mood-ring analog). Stock BLE protocol exposes 0.1°C skin temp (30-min historical + live streaming during connection) + HRV (RMSSD), fully reverse-engineered by two independent open-source clients (`stansz/smart-ring`, `dm94/colmi-ha`) + Gadgetbridge production support. **No custom firmware required** — the community has done the protocol work; a BLE client on any SSEED-node-in-range collects the data. Chipset: vendor R09 specifications list Realtek RTL8762 ESF (checked 2026-09-21), superseding the earlier RF03 inference; exact silicon in the owned unit remains unverified. CFW investigation and BLE probe: [`tools/colmi/README.md`](tools/colmi/README.md). ~$18-50 on AliExpress. **⚠️ R10/R11/R12 do NOT have temperature sensors** (verified via vendor pages 2026-09-13) — do not substitute up-model; only R09 fits this use case. **⚠️ Reported HR/HRV is low-confidence** — expert tip (Tan Gemicioglu, Cornell Tech): Colmi HR tested poorly vs Polar H10 ECG; prefer the raw PPG stream + own models for HRV, and confirm the R09 exposes raw PPG over stock BLE before relying on the HRV leg (skin-temp primary is unaffected). See [`notes/2026-09-14-colmi-ppg-vs-reported-hrv-tip.md`](notes/2026-09-14-colmi-ppg-vs-reported-hrv-tip.md). Full research + candidate ranking + landmines: [`notes/2026-09-13-smart-rings-cfw-scope.md`](notes/2026-09-13-smart-rings-cfw-scope.md).

**SSEED-presence angles unique to a wearable biosignal ring:**
- **Autonomic state as SSEED signal.** Skin temp + HRV together give a per-user ANS-state read — sympathetic (stressed/activated) vs. parasympathetic (calm/recovered). SSEED events can be conditioned on this: e.g. suppress certain interruptions when user is high-sympathetic-tone, or shift the emote-display's palette to a calming set.
- **Passive presence signal.** Ring in BLE range of a SSEED node = user is here; ring out of range = user has left the physical space. Cleaner than motion-sensor-based presence.
- **Cross-modal handshake with MoniCard.** MoniCard's NFC tap-in station could carry a per-user identity anchor that the ring's BLE-in-range corroborates — two independent presence signals, harder to spoof or accidentally trigger.

## Hardware inventory already on-hand

- **Flipper Zero** (the operator). Load-bearing for this arc: **BLE sniffer** (capture vendor-app ↔ badge traffic on pairing / OTA / factory-reset flows — feeds RE work beyond what ElectronicCats already documented), **NFC read/write/emulate** on NTAG213/215/216 + MIFARE Classic + Ultralight + ISO 14443A/B (program stickers from CLI without phone app, emulate tags for testing), sub-GHz radio (433/315/868/915 for future ambient-sensor pathways), U2F/FIDO (per-node identity token option), general GPIO+IR+iButton. Immediate use: on-receipt BLE fingerprint probe (Flipper scans the badge's advertised name + service UUIDs in seconds; identifies ecosystem before any CLI install).
- **nRF52840 dongles × 2** (the operator). The standard high-quality BLE RE rig — better than Flipper for BLE-specific deep work:
  - One dongle running Nordic's `nRF Sniffer` firmware = raw over-the-air capture on all 40 BLE channels simultaneously → Wireshark decodes L2CAP + ATT + GATT layers = full protocol observation with timestamps.
  - Second dongle as **BLE peripheral emulator** (fake being a badge, see how the vendor app responds — MITM without opening the target).
  - Alternately, flashable as an OTA-firmware writer via `nRF Connect for Desktop`.
  - Cheaper than dedicated logic analyzers; Flipper is better for cross-protocol work (NFC + sub-GHz + IR) but nRF52840 wins on BLE fidelity.
- **Programming / debug adapters** (the operator, 2026-09-22) — the wired-flash + SWD toolkit for the badge/ring CFW arcs. **ST-Link V2** (SWD/SWIM; RTL8762E read-only flash dump), an **FT234 USB-UART** (basic UART, no DTR so limited for rtltool), and an **FT232 USB-UART** with DTR#/RTS# + 3.3V select (the correct RTL8762E ROM-UART reflash adapter). Full per-adapter catalogue with photos + rtltool suitability: `inventory/debug-adapters/` (inventory not published).
- **Spotify Car Thing** (the operator). 800x480 touchscreen + rotary knob + 4 preset buttons + back button, Amlogic S905D2 SoC. Biggest, richest output surface on hand — a full Chromium kiosk rather than a BLE image target. Flashed 2026-09-13 with **[BridgeThing](https://bridgething.com)** (see below).

### Car Thing — BridgeThing firmware

**What's on it:** BridgeThing `0.12.10+image.0.2.5` (stable channel), flashed 2026-09-13 over a previous years-old DeskThing install. BridgeThing ([JoeyEamigh/bridgething](https://github.com/JoeyEamigh/bridgething), MIT) replaces the stock Spotify app with a Rust daemon + Chromium webapp runtime + phone/desktop gateway. Separate project from DeskThing (ItsRiprod), by the author of `flashthing`. Desktop companion app `0.12.8` installed on the operator's Windows PC.

**Why it matters for SSEED-presence:** third-party webapps are first-class — `bun create bridgething` scaffolds a Vite + React + Tailwind app wired to the `@bridgething/client` SDK (daemon WebSocket on `:8891`). Relevant SDK surfaces: `net` (fetch/WebSocket proxied through the connected companion app — LAN endpoints reachable when the companion is on the LAN), `forward` (messages from a desktop extension — Deno process run by the desktop app), `store`, `config` (manifest-declared user settings), `hardware` (backlight). Install onto device with `bun run push` (SSH + gateway `:8892`); distribute via a "source" catalog URL. Knob/button delivery to webapps is undocumented — verify on-device by logging `keydown`/`wheel`.

**SSEED Presence webapp — [`carthing/`](carthing/)** (bun workspace scaffolded by `create-bridgething`, app in `carthing/apps/presence`). First working SSEED-presence output surface. Full-screen state display: big glyph + state name + label/detail, colored per state. Intent, design principles, state semantics, and roadmap: [notes/2026-09-13-carthing-presence-intent.md](notes/2026-09-13-carthing-presence-intent.md).
- **Feed protocol:** set `feed_url` (ws:// or wss://) in the app's settings in the companion app. The app opens it through `client.net` (so the URL resolves from the companion's network, e.g. `ws://<pc-lan-ip>:8787` when the desktop companion is connected). Each text frame is JSON: `{"state": "idle|working|thinking|attention|away|error", "label"?: string, "detail"?: string, "source"?: string}`. Unknown states are dropped; last good frame persists in `client.store` across restarts. Reconnects with backoff up to 30s.
- **Demo mode** (no feed URL, or feed down): knob cycles states, presets 1-4 = idle/working/thinking/attention. Controls are ignored while a feed is live so the display never contradicts SSEED.
- **Test feed:** `bun apps/presence/scripts/feed.ts [port]` (from `carthing/`) — WebSocket server on `0.0.0.0:8787`, type `working building arc 12` + enter to publish, auto-cycles after 10s idle.
- **Loop:** `bun run check` (typecheck + build + catalog validation), `bun run --cwd apps/presence push` (install on the USB-connected Car Thing, SSH as root, no password on the BridgeThing image), `bun run dev:device` (hot reload on the device screen).
- **Windows fix carried locally:** the generated `scripts/push.ts` built its repo path from `new URL(import.meta.url).pathname` → `C:\C:\...`; patched to `fileURLToPath` (same fix carried on `carthing/apps/mic-publisher/scripts/push.ts` — the `create-bridgething` scaffold generates both). Worth upstreaming to `create-bridgething` (the bad cwd surfaces as a misleading `ENOENT: uv_spawn 'bun'`).
- **Not yet wired:** `carthing/.github/workflows/` only run from the repo root, so catalog publishing to GitHub Pages is inert until they're moved/adapted.

**SSEED mic-publisher webapp — [`carthing/apps/mic-publisher/`](carthing/apps/mic-publisher)** (v0.1.0, landed 2026-09-14 in commit `4fd82668`). Car Thing → Echo integration via the ADR-207 MQTT raw-PCM affordance. Captures the Car Thing's on-board mic via Web Audio (browser-native echo cancellation), resamples to 16 kHz mono, and publishes 20ms i16-LE frames from the desktop-side extension to Echo's broker on topic `echo/input/raw_pcm/carthing`. The webapp itself never publishes directly — audio flows webapp → BridgeThing `forward` channel → Deno extension → MQTT broker, so LAN-broker reachability lives in the extension's host, not the webapp's chromium sandbox.
- **MQTT client:** hand-rolled MQTT 3.1.1 publish-only (no external client dep), spec-verified byte-for-byte against the OASIS spec. Publish-only shape means no subscribe path to audit for security.
- **Settings:** `broker_host` + `broker_port` in the app's settings in the companion app. Mic-only — no TTS routed back to the Car Thing speaker yet.
- **Echo-side config:** the daemon's `[mqtt_audio_source].topic` supports the MQTT wildcard `echo/input/raw_pcm/#` — that catches per-source suffixes (`/carthing`, and any future publisher on `/demo` etc.) with no daemon-code change.
- **Source tagging (deferred):** the current adapter forwards the payload but not the topic-derived source tag; per-source disambiguation for concurrent multi-mic scenarios is filed as `sseed-config` T-3713 (activate when the operator wants demo-app + Car Thing running side-by-side).
- **2026-09-14 pivot (webapp mic path is dead on the CrKey kiosk):** activation surfaced that the Car Thing's chromium build stubs `getUserMedia` and `getDisplayMedia` to always throw `NotSupportedError`, so the webapp+extension capture architecture cannot run on this device. Pivoted to native on-device capture: `arecord` on device, outbound `/dev/tcp` to a laptop-side Python listener that MQTT-publishes to the server broker. Full write-up: [notes/2026-09-14-carthing-mic-pivot-to-native-arecord.md](notes/2026-09-14-carthing-mic-pivot-to-native-arecord.md). The mic-publisher webapp bundle stays in-tree as reference for future non-CrKey targets.

**Flashing procedure (Windows):**
1. Driver: WinUSB bound to `VID_1B8E&PID_C003` ("GX-CHIP"). Terbium driver installer: `irm https://driver.terbium.app/get | iex`.
2. USB burn mode: hold **buttons 1 + 4** while plugging in (screen stays dark).
3. Flasher: `cargo +stable-x86_64-pc-windows-msvc install flashthing-cli` (the GNU toolchain fails on missing `dlltool`).
4. Image: from `https://ota.bridgething.com/manifest.json` → `releases[<version>].download` (zip, ~407 MB; verify SHA-256 from the manifest).
5. `flashthing-cli <image.zip>` — ~4 min (boot0/boot1 + 1.43 GB sparse user area + 201 MB).
6. Unplug, replug without buttons.

**Gotcha:** after the BL2 stage the device re-enumerates and flashthing gives it ~8s to reappear. First attempt failed with `Device not found` (device fell through to booting the old OS — nothing written, no harm); straight retry succeeded with a ~1.4s re-enumeration. If it happens: re-enter burn mode and retry. Recovery for a real brick: `flashthing-cli --unbrick`.

## NFC tags — tap-identity substrate

MoniCard (§Candidate devices → MoniCard family) carries NFC natively for stock business-card-exchange; separate NTAG stickers extend the surface for tap-in stations, per-item identity anchors, and cheap distributable identity tokens. Three tiers by user-memory capacity for standard NDEF payloads (URL, vCard, small JSON), all NXP-genuine:

| Chip | User memory | Fit | Notes |
|---|---|---|---|
| **NTAG215** | 504 B | Sweet spot — URL + small vCard + amiibo-style dumps | What most bulk packs are; best value-per-capacity |
| **NTAG216** | 888 B | Larger payload — multi-URL fallback, longer vCards, JSON blobs | ~1.5–2× NTAG215 price |
| **NTAG213** | 144 B | Cheapest floor — URL or short URI only | Bulk "tap-to-open-link" use where no capacity headroom is needed |

Off-list, worth naming so they don't get bought by accident:

- **MIFARE Classic 1K** (1024 B) — appears in bulk listings and looks attractive on capacity. iPhone can only read its UID, not its content. Skip for anything iOS-facing.
- **NTAG424 DNA** — different tier; crypto/authenticated reads (product auth, ticketing surfaces). Reach for it only when a static NDEF payload isn't enough.

**Genuine-NXP check.** No-name "compatible NTAG215" clones exist and misbehave (short writes, EEPROM wear, occasional NDEF-parse mismatches on iOS). Prefer listings that name-drop NXP explicitly and are honest about the chip die-marking; the Flipper Zero on-hand will read the die-marking in seconds on-receipt for verification.

## Design surfaces (sketches, not commitments)

### Emote-display driver
- SSEED events (state changes, user presence, arc milestones) → asset-map lookup → CLI invocation on an SSEED node within BLE range of the badge.
- **Design questions when this becomes real work:**
  - Which SSEED node holds the driver — one dedicated "presence-driver" node per badge (simplest) vs. any-node-in-range pool with lease/lock (harder, more resilient).
  - Asset library shape — small git-tracked set of moods (parallel to the agent_a-sticker set in `sseed-config/assets/stickers/agent_a/`), state → asset mapping in a config.
  - BLE reliability — badge off/out-of-range → fail-quiet vs. queue-and-retry policy.
  - Rate limits — monicard-cli has retry logic + size warnings; most of the work is done.

### Ambient-mic presence layer (much earlier stage)
- Per-room mic nodes running ReSpeaker + local DSP; emit only structured presence events (VAD-on/off, DoA azimuth, coarse speaker classification), NEVER raw audio streams. Privacy gate is structural, not policy.
- SSEED subscribes to the event stream; identity/location layer consumes.
- Not-yet-designed: node topology, event schema, node ↔ SSEED transport.

## Latency projections (napkin, MoniCard-family)

BLE 4.x/5.0 real-world for consumer badge silicon: 20-100 KB/s effective throughput. Per-emote-swap budget:
- Static PNG (~10 KB): 0.5-2s transport + 1-2s framing/ACK/handshake overhead = **~2-3s total**
- Small GIF (~30 KB): **~3-5s total**
- Medium GIF (~100 KB): **~5-10s total**

Not real-time-reactive (sub-second is out), but "ambient status that changes as arcs progress" — 2-5s per swap — works cleanly. Ground-truth path: MCard-StarterKit ships a "Transfer-time Estimator" module — run it against the candidate asset library once hardware's in hand for real numbers.

## License

MIT, see [LICENSE](LICENSE). Third-party components and assets are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
