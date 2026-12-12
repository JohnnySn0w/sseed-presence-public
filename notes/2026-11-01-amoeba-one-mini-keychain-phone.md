# Amoeba One: keychain-phone reference for SSEED Presence

Date captured: 2026-11-01 UTC  
Primary source: [Amoeba One Kickstarter campaign](https://www.kickstarter.com/projects/amoebaone/amoeba-one-mini-keychain-phone)  
Creator site: [amoebaone.com](https://www.amoebaone.com/)

## Status and evidence quality

Amoeba One is a live crowdfunding campaign for a keychain-sized Android phone, not a shipped product or independently tested platform. Specifications, compatibility, schedule, durability, and manufacturing readiness below are creator claims unless explicitly described otherwise. Kickstarter rewards are not retail purchases and delivery is not guaranteed.

At capture time the campaign reported **$327,274 from 2,849 backers against a $25,000 goal** (1,309% funded). It launched on 2026-10-13 and Kickstarter's live metadata gave a 2026-11-27 deadline; campaign artwork still said November 13 and appears stale. All device rewards estimated delivery in October 2027. Totals and reward availability are dynamic.

## Product in one paragraph

Amoeba One is pitched as a colorful, utility-first mini-phone that clips directly to keys, a bag, or a belt loop. It combines a wavy glass touchscreen, stainless-steel structural core, protective silicone shell, integrated carabiner, and one mechanically swiveling camera with a custom Android-based system. The intended app set covers calls, messages, maps, rides, music, and banking while excluding social feeds. Its relevance to SSEED Presence is mostly industrial design and carry behavior: it makes a small connected object feel like expressive jewelry rather than a shrunken generic phone. Its published engineering detail is too sparse to validate our display, voice, capture, or edge-audio implementation.

## Campaign claims

### Published hardware line

| Area | Campaign claim | Important unknowns |
|---|---|---|
| Memory and storage | `4+32GB`, apparently 4 GB RAM and 32 GB internal storage | Memory technology, usable capacity, microSD support |
| Battery | 1,000 mAh | Runtime, chemistry, charging rate, replaceability, thermal behavior |
| Cellular | 4G, physical SIM, bring your own SIM, optional Amoeba plan, “100+ carriers” | LTE bands/category, modem, VoLTE and carrier certification, carrier matrix, eSIM |
| Local radios | Wi-Fi and Bluetooth | Standards, bands, profiles, coexistence and power measurements |
| Port | USB-C | Charging/data modes, USB host support |
| Display | Irregular or wavy glass touchscreen | Size, resolution, panel type, brightness, refresh rate, controller |
| Camera | One pop-out camera that swivels 360 degrees to face inward or outward | Sensor, image quality, autofocus, durability; this is camera orientation, not 360-degree imaging |
| Enclosure | Stainless-steel inner core, silicone outer shell, integrated clip-on carabiner | Dimensions, weight, ingress/drop ratings, repairability |
| Audio | Calling and music are advertised, so capture and playback paths are implied | Microphones, speaker, codec, AEC, VAD, beamforming, latency and measured call quality |
| Other sensors | None specified | GNSS, NFC, IMU, proximity, ambient light, compass and haptics |

Five swirl colorways are shown: Mango Orange, Berry Swirl, Cotton Candy, Lagoon Swirl, and Lime Soda. The campaign also offers a spiked silicone shell and surprise “Weirdoz” variants. An older pre-campaign 600 mAh figure is superseded by the live campaign's 1,000 mAh claim, but neither is a runtime measurement.

### Software and intended use

The campaign describes a custom Android-based OS and a curated, utility-first app model. Calls, text, navigation, rideshare, music, and banking are named; social-feed apps are deliberately absent. It positions the device as either a first phone or a distraction-reduced secondary phone.

The campaign does not publish the Android version, Google Mobile Services or Play Store status, app-distribution model, security-patch lifetime, update policy, bootloader policy, privacy boundary, or voice-assistant architecture. Those omissions make “Android based” insufficient evidence that a named app, bank, carrier, or security-sensitive workflow will work.

### Development and delivery risk

The creator shows prototypes and development work but gives no independently audited EVT, DVT, or PVT state. It names tariffs and a potentially lengthy cellular-certification process as schedule risks, with budget and timeline buffers as the stated mitigation. A custom compact phone adds several hard problems at once: radio and carrier approvals, Android adaptation, a moving camera mechanism, battery and antenna performance in an irregular enclosure, manufacturing scale-up, and worldwide fulfillment.

The campaign says the company received $10,000 from a startup competition, reached the New York Business Plan Competition finals, and holds a design patent. These are not evidence of production readiness. The stated anti-obsolescence and Nokia-like durability goals also remain aspirational without repair, parts, update, or battery-replacement commitments.

## Campaign pricing snapshot

Single-device tiers ranged from **$94 to $129** at capture time, depending on random versus selected color and standard versus spiked shell. A $99 super-early-bird tier and $109 spiked equivalent were sold out. Three-device tiers were $285 or $299; a five-device tier was $450. All listed device tiers estimated October 2027 delivery.

This pricing is useful only as campaign-positioning evidence. It should not be treated as a bill-of-materials estimate or eventual retail price.

## Relevance to the sseed-presence goals

| Goal | Relevance | Read for sseed-presence |
|---|---|---|
| **G1 — instant emote display** | High as product-design evidence | The colorful shells, wavy face, integrated attachment, and character-object treatment support an expressive presence surface. No display controller, framebuffer, render latency, or instant-swap measurement is published. Our selected 1.85B remains the implementation evidence. |
| **G2 — low-latency voice out** | Low-medium | Calls and music validate the product expectation that a tiny carried object can speak. No codec, amplifier, speaker, streaming, acoustic, or latency detail validates the G2 pipeline. |
| **G3 — retain a day of VAD-positive speech locally** | Low | Thirty-two gigabytes is directionally compatible with our capacity estimate, but internal Android storage shared with an OS is not an architecture. There is no removable storage or continuous-capture claim. The 1.85B's 4-bit SDMMC microSD path is much stronger evidence. |
| **G4 — gate voice at the edge** | None | No microphone topology, AEC, VAD, beamforming, noise suppression, DSP budget, or edge/cloud split is disclosed. It should not change the ESP-SR AFE plan. |
| **G5 — connection agnostic** | High as a future-facing contrast | Wi-Fi, Bluetooth, and standalone 4G in a keychain form show why later cellular independence is appealing. Missing bands, VoLTE approvals, carrier evidence, and power data—and the campaign's own certification warning—support keeping cellular behind our transport abstraction rather than putting it in P0. |

## Comparison with the selected Waveshare 1.85B

| Area | Amoeba One campaign | Selected 1.85B |
|---|---|---|
| Role | General-purpose Android mini-phone | Purpose-built ESP-IDF presence node |
| Display | Wavy touchscreen; specifications absent | Known 1.85-inch, 360×360 ST77916 QSPI touch LCD |
| Compute | Not published | ESP32-S3R8, 8 MB PSRAM, 16 MB flash |
| Audio | Calls/music implied; topology absent | Dual microphones through ES7210; ES8311 playback and speaker/amp path |
| Storage | 32 GB internal claimed | 4-bit SDMMC microSD/TF slot selected specifically for G3 |
| Radios | 4G, Wi-Fi, Bluetooth claimed | Wi-Fi 4 and BLE 5; cellular intentionally deferred |
| Battery | 1,000 mAh claimed; runtime absent | External 3.7 V battery path and BQ27220 gauge; capacity can be selected and measured |
| Carry design | Integrated carabiner, silicone/steel/glass shell | 61.6 mm round, 14.6 mm CNC-aluminum badge; final attachment design still open |

The Amoeba is therefore an industrial-design and everyday-carry reference, not a candidate replacement board. Buying or waiting for it would not retire any present P0-P4 engineering risk.

## Design ideas worth carrying forward

1. **Make attachment structural.** Integrate the clip, pin, or loop into the enclosure rather than treating a lanyard as an accessory added after industrial design.
2. **Use a soft replaceable skin over a rigid core.** A silicone shell can absorb wear, change the object's personality, and be replaced without touching electronics.
3. **Treat color and texture as persona state.** Standard and deliberately strange/spiked shells show how one electronics platform can support restrained and playful embodiments.
4. **Design an object, not a dev board case.** The irregular face and visible material choices make the device socially legible as a charm. SSEED can keep its round display while giving the enclosure a stronger character identity.
5. **Keep cellular as a transport plug-in.** The appeal is real, but so are certification, carrier, antenna, power, and recurring-cost penalties. The current Wi-Fi/BLE node should preserve a later cellular-backhaul seam instead of absorbing a modem now.
6. **Do not inherit the mini-phone scope.** Banking, rideshare, maps, cameras, and general Android app support add little to G1-G5 and would bury the presence experiment under platform work.

## Verification queue if the device becomes decision-relevant

- Obtain the exact dimensions, weight, display specification, SoC/modem, LTE band table, carrier certifications, and VoLTE status.
- Verify Android version, app distribution, Google-service dependency, update lifetime, security policy, and bootloader posture.
- Look for production-sample measurements of standby, talk time, charging, thermal behavior, reception, call quality, camera mechanism life, and enclosure durability.
- Verify repairability, battery replacement, spare shells/parts, and post-campaign support commitments.
- Revisit after independent reviewers receive production hardware; campaign renders and prototypes cannot answer these questions.

## Bottom line

Amoeba One is compelling evidence that a connected personal device can be **carried as expressive jewelry** rather than tolerated as another black rectangle. The integrated attachment, protective/personality shell, bold visual language, and utility-without-feed framing are worth retaining. It supplies almost no evidence for SSEED's hard technical requirements, however. The right move is to borrow its enclosure and carry-pattern thinking while continuing P0-P4 on the known 1.85B audio, display, and removable-storage substrate.
