# Seeed Studio ReSpeaker series recon — 2026-09-13

**Ask:** The operator — "is the seeed studio respeaker a candidate device? if not, https://www.seeedstudio.com/respeaker-series — research and put it in the repo."

## TL;DR

**Partial fit, and the partial-ness is the finding.** Every current ReSpeaker SKU is designed, marketed, and DSP-tuned as a **voice-capture front end** (beamforming + AEC + far-field pickup feeding an ASR/voice-assistant pipeline) — that's Echo-project territory, not sseed-presence's. But the same on-chip DSP exposes **VAD and direction-of-arrival as raw metadata over USB/I2S control commands**, independent of ever touching the PCM stream — and Seeed ships a Python script (`respeaker_get_doa.py`) that does exactly that. Used in that mode, the hardware satisfies this repo's own design sketch ("emit only structured presence events … NEVER raw audio streams," README.md line 151) as a metadata-only ambient-presence sensor. One SKU — the **Sound Event Detection Module D1** — is a native fit for "ambient sensing" with no voice-capture repurposing needed at all. Primary sseed-presence candidates: **ReSpeaker Flex XVF3800** (embeddable multi-room node) or **Sound Event Detection Module D1** (cheapest, purpose-built, zero speech content). Everything wearable/transcription-shaped (reSpeaker Clip) is Echo-project scope, not sseed-presence.

This confirms and fleshes out the one-line placeholder already in README.md ("Input — ambient / audio pickup" section) and the existing sseed-config cross-reference (T-3657, target agent_d, "Echo audio-front-end + SSEED ambient-presence angles") — this report is the research those pointers were waiting on.

## Series overview

Fetched directly from the landing page (`respeaker-series`) plus each linked product page, 2026-09-13. All prices are single-unit list (10+ bulk price in parens where shown).

| SKU | Function | Price | Status |
|---|---|---|---|
| [reSpeaker Clip](https://www.seeedstudio.com/respeaker-clip-wearable-ai-recorder.html) | Wearable AI voice recorder — clip-on, OLED display, cloud/local transcription | $75.90 ($72.90) | Current |
| [reSpeaker Flex XVF3800 Circular-4](https://www.seeedstudio.com/reSpeaker-Flex-XVF3800-Circular-4-p-6737.html) | Split-board 4-mic circular array + separate core board, for embedding in robots/enclosures | $57.99 ($51.99) | Current |
| [reSpeaker Flex XVF3800 Linear-4 w/ XIAO ESP32S3](https://www.seeedstudio.com/reSpeaker-Flex-XVF3800-Linear-4-with-XIAO-ESP32S3-p-6736.html) | Same split design, linear array, bundled with an ESP32S3 MCU for a self-contained networked node | $63.99 ($58.99) | Current |
| [reSpeaker XVF3800 USB Mic Array](https://www.seeedstudio.com/ReSpeaker-XVF3800-USB-Mic-Array-p-6488.html) | Integrated (non-split) 4-mic circular USB device, bare board | $60.99 ($54.99) | Current |
| [reSpeaker XVF3800 USB 4-Mic Array With Case](https://www.seeedstudio.com/ReSpeaker-XVF3800-USB-4-Mic-Array-With-Case-p-6490.html) | Same as above, cased | $59.90 | Current |
| [reSpeaker XVF3800 With Case + XIAO ESP32S3](https://www.seeedstudio.com/ReSpeaker-XVF3800-With-Case-XIAO-ESP32S3-p-6628.html) | Cased XVF3800 + onboard ESP32S3, ESPHome/Home Assistant voice-satellite target | $64.90 | Current |
| [reSpeaker Lite](https://www.seeedstudio.com/ReSpeaker-Lite-p-5928.html) | 2-mic USB array, XMOS XU316, entry-level AEC/noise suppression | $24.90 | Current |
| [reSpeaker 2-Mics Pi HAT](https://www.seeedstudio.com/ReSpeaker-2-Mics-Pi-HAT.html) | Raspberry Pi HAT, 2 analog mics + WM8960 codec, VAD/DoA/keyword-spot in software | $13.99 ($11.99) | Current |
| [Sound Event Detection Module D1](https://www.seeedstudio.com/Sound-Event-Detection-Module-D1-p-6652.html) | XIAO expansion board — classifies 5 discrete sound events (baby cry, glass break, gunshot, alarm, snore) fully on-edge | $18.90 ($17.90) | Current |
| [ReSpeaker Mic Array v2.0](https://www.seeedstudio.com/ReSpeaker-USB-Mic-Array-p-4247.html) (XVF3000) | Predecessor 4-mic circular USB array, older XMOS chip | $70.99 ($60.99) | Current, but superseded — costs *more* than the newer XVF3800 for a strictly older feature set |
| [ReSpeaker Core v2.0](https://www.seeedstudio.com/ReSpeaker-Core-v2.0-p-2653.html) | Standalone 6-mic circular SBC (all-in-one Linux board, no separate host needed) | — | **Discontinued** — product URL now 301-redirects to an unrelated Grove sensor page, the classic Seeed URL-recycle-on-EOL signature |
| [ReSpeaker 4-Mic Linear Array Kit for Raspberry Pi](https://www.seeedstudio.com/ReSpeaker-4-Mic-Linear-Array-Kit-for-Raspberry-Pi.html) | Pi HAT, 4-mic linear, 180° detection | $29.90 | **Discontinued** (explicit "Discontinued" store badge on page) |
| [ReSpeaker 6-Mic Circular Array Kit for Raspberry Pi](https://www.seeedstudio.com/ReSpeaker-6-Mic-Circular-Array-Kit-for-Raspberry-Pi.html) | Pi HAT, 6-mic circular, 360° detection, 12 RGB LEDs | $39.90 | **Discontinued** (explicit "Discontinued" store badge on page) |

One further legacy SKU — "ReSpeaker 4-Mic Array" (circular, no audio-out, Grove-only) — is named in Seeed's own [ReSpeaker Product Guide](https://wiki.seeedstudio.com/ReSpeaker_Product_Guide/) wiki page but I could not locate a live product-page URL for it in this pass; **could not determine** current sale status — treat as likely folded into the same EOL wave as the two Pi array kits above, not confirmed.

## Fit assessment vs sseed-presence scope

Per README.md, "rich presence" here means two directions: (a) **output** — SSEED state driving a badge/display, and (b) **input** — "Multi-room mic arrays or similar sensors pick up who is where, direction-of-arrival, voice-activity, **without full transcription**. Feeds SSEED's identity/location awareness without a captured stream." ReSpeaker is entirely an **input-axis** candidate — nothing in the line does display/output.

The tension: every ReSpeaker SKU's headline spec sheet is written for **downstream ASR** — "5m far-field pickup," "AEC/beamforming/noise suppression," "for Amazon Alexa Voice Service / Google Assistant / Home Assistant voice satellite." That is the literal shape of Echo's voice-line, not sseed-presence's ambient-sensing shape. The repo's own README already anticipates this exact tension (line 79): ReSpeaker serves "(a) hardware audio front-end for Echo … (b) multi-room mic nodes for presence detection via VAD without full transcription (privacy + cost gate)." This recon confirms (b) is real and buildable, not just a hopeful framing — the DSP chips expose VAD-state and DoA-angle as **discrete control-plane reads**, separate from the PCM audio path:

- The vendor's own [`reSpeaker_XVF3800_USB_4MIC_ARRAY`](https://github.com/respeaker/reSpeaker_XVF3800_USB_4MIC_ARRAY) repo ships `python_control/respeaker_get_doa.py` — a script whose entire job is reading the direction-of-arrival register, nothing else (verified via GitHub API directory listing, 2026-09-13).
- VAD and DoA are read the same way any USB HID/I2S control-command would be issued — a sseed-presence driver would never need to open the audio endpoint to get these two signals.

So the fit is genuinely **per-deployment-mode**, not per-SKU: same hardware, two different consuming applications. A sseed-presence node built on this hardware needs a **structural** guarantee (per the README's own "privacy gate is structural, not policy" language) that the driver code never opens the PCM/USB-audio endpoint — that's a software-architecture commitment the report can surface but not verify in advance of that driver existing.

One SKU breaks this pattern cleanly in sseed-presence's favor: the **Sound Event Detection Module D1** does no speech processing at all — it classifies discrete acoustic events (baby cry, glass break, gunshot, alarm, snore) and emits only the classification result, natively, with no repurposing needed. That is the one ReSpeaker-family device that is ambient-sensing-native rather than voice-capture-repurposed.

## Candidate-device shortlist

### 1. ReSpeaker Flex XVF3800 (Circular-4 or Linear-4 w/ XIAO ESP32S3)
- **Link:** [Circular-4](https://www.seeedstudio.com/reSpeaker-Flex-XVF3800-Circular-4-p-6737.html) $57.99 ($51.99 at 10+) · [Linear-4 w/ XIAO](https://www.seeedstudio.com/reSpeaker-Flex-XVF3800-Linear-4-with-XIAO-ESP32S3-p-6736.html) $63.99 ($58.99 at 10+)
- **Form factor:** Split design — mic-array board and processing-core board connect via FPC ribbon, so the array can be embedded anywhere in an enclosure while the core board sits elsewhere. The Linear-4-w/-XIAO variant bundles a Seeed XIAO ESP32S3 MCU directly, making the whole thing a self-contained WiFi/BLE-networked node — no separate host computer required.
- **Key specs:** 4 mics (circular or linear), XMOS XVF3800 DSP, on-chip AEC + AGC + DoA + VAD + dereverberation + beamforming + noise suppression, ~5m far-field range, dual I2S/USB control modes.
- **Power/interface:** I2S or USB depending on mode; the XIAO variant runs off the ESP32S3's own power/network stack.
- **Open-firmware status:** The XMOS DSP firmware itself is **closed** — Seeed's own repo ([`xmos_firmwares/`](https://github.com/respeaker/reSpeaker_XVF3800_USB_4MIC_ARRAY/tree/master/xmos_firmwares)) ships only precompiled `.bin` DFU images (verified via GitHub API — 8 `.bin` files, no source, in `xmos_firmwares/usb`), no source, no declared repo license. The **control layer is open**: `python_control/respeaker_get_doa.py` and `xvf_host.py` are plain Python source, plus a community [ESPHome integration](https://github.com/formatBCE/Respeaker-XVF3800-ESPHome-integration) exists for the Home-Assistant-voice-satellite use case. This is a materially different "openness" shape than the R09 smart ring's community-reverse-engineered protocol or the ebadge line's BLE-CFW-replaces-OEM-firmware pattern — here the vendor gives you the control API but not the DSP internals, and there's no CFW angle at all (nobody's replacing the XVF3800's own firmware; you just don't read the audio it can also produce).
- **Pros:** Cheapest fully-featured DSP option with DoA+VAD on-chip; split design suits multi-room embedding; XIAO variant is a complete node with no host dependency.
- **Cons:** Newest SKU (2026), no long-run community track record yet; "openness" is control-API-only, not firmware-source; still fundamentally voice-capture-shaped hardware being asked to do a metadata-only job.

### 2. Sound Event Detection Module D1
- **Link:** [seeedstudio.com/Sound-Event-Detection-Module-D1](https://www.seeedstudio.com/Sound-Event-Detection-Module-D1-p-6652.html) — $18.90 ($17.90 at 10+)
- **Form factor:** Small expansion board for the Seeed XIAO MCU family.
- **Key specs:** On-edge classifier for 5 acoustic event classes (baby cry, glass break, gunshot, T3/T4 alarm tones, snore) — no mic-count/beamforming spec published (not a far-field array; single-purpose sensor, not a directional array). Purpose-built for "strong local data privacy protection … real-time sound event detection."
- **Power/interface:** XIAO expansion-board form factor (I2C/pin-header, whatever the specific XIAO carrier uses — not independently verified in this pass).
- **Open-firmware status:** **Could not determine** — no GitHub repo for this specific module surfaced in this research pass; treat firmware openness as unknown, not assumed-open.
- **Pros:** The only SKU in the whole series that is natively ambient-sensing rather than repurposed voice-capture hardware — zero speech content ever exists in its output. Cheapest candidate. Native ESPHome/Home Assistant integration matches the geo-hook arc's existing HA-based infrastructure (per README's badge-driver section referencing the same HA integration path).
- **Cons:** Narrow, fixed event taxonomy (5 classes) — not a general presence/VAD/DoA sensor, so it's a different kind of "ambient sensing" than multi-room voice-activity detection; doesn't answer "who is where," only "did X sound happen."

### 3. ReSpeaker 2-Mics Pi HAT (for a Raspberry-Pi-hosted node)
- **Link:** [seeedstudio.com/ReSpeaker-2-Mics-Pi-HAT](https://www.seeedstudio.com/ReSpeaker-2-Mics-Pi-HAT.html) — $13.99 ($11.99 at 10+)
- **Form factor:** Raspberry Pi 40-pin HAT (vendor spec table lists compatibility through Pi 3B+/4B; Pi 5 compatibility not stated on the page — unverified).
- **Key specs:** 2 analog mics, WM8960 codec, on-board "software algorithm" VAD + DoA + keyword-spot, ~3m capture radius, 3 APA102 RGB LEDs, 1 user button.
- **Power/interface:** Riding on the host Pi's 40-pin header — needs a Pi as host (unlike the Flex-w/-XIAO or Core v2.0, no standalone-node option here since Core v2.0 is discontinued).
- **Open-firmware status:** Driver is the community/vendor [`seeed-voicecard`](https://github.com/respeaker) ALSA driver (per the `respeaker` GitHub org's pinned-repo list) — open source, actively used across the whole legacy Pi-HAT line.
- **Pros:** Cheapest per-room-node component if you already plan a Pi per room; VAD+DoA claimed even at only 2 mics (lower DoA angular resolution than a 4-mic array, unverified precision).
- **Cons:** Requires a full Raspberry Pi as host (higher per-node bill-of-materials than the Flex-w/-XIAO's single-board approach); 2-mic DoA is coarser than 4-mic; no case bundling in the base SKU.

## Adjacent-fit devices — Echo project scope, not sseed-presence

Per this repo's own hand-off point, these belong in **Echo's voice-line** ([project_echo_voice_line_to_sseed](/) memory pin territory), not here — flagged rather than silently dropped:

- **reSpeaker Clip** ($75.90) — wearable AI recorder, dual PDM mics, OLED display, BLE 5.3 + WiFi, 2GB storage, **vendor-published open-source firmware** (Zephyr RTOS on nRF5340 + nRF7002, Apache-2.0-licensed, [`Seeed-Studio/reSpeaker_Clip`](https://github.com/Seeed-Studio/reSpeaker_Clip)) built specifically around cloud/local LLM transcription (OpenAI, Claude). This is a full personal voice-capture-and-transcribe device — the polar opposite of "no captured stream." Genuinely interesting for Echo (a wearable, open-firmware voice line with real vendor SDK support), zero fit here.
- **reSpeaker XVF3800 USB Mic Array / With Case / With Case+XIAO** in their **designed use mode** (i.e., feeding a Home Assistant voice-assistant pipeline or ESPHome voice satellite) — same hardware as the sseed-presence candidate above, but consumed for its intended purpose (full audio capture → ASR) rather than metadata-only. If Echo wants a hardware audio front end with onboard AEC/DoA "for free" (as README line 79 already frames it), this is that device — just note it's the SAME physical SKU as candidate #1 above, differentiated by which software layer touches it.
- **ReSpeaker Lite** ($24.90) and **ReSpeaker Mic Array v2.0** ($70.99, superseded) — same voice-capture-first framing at smaller scale; no unique sseed-presence angle beyond what Flex/XVF3800 already covers, so not separately shortlisted.

## Open questions / could-not-determine

- Whether a sseed-presence driver reading only VAD/DoA registers over USB actually avoids opening the USB-audio class endpoint at the OS level (i.e., is the metadata-only mode achievable without the host OS ever exposing a "microphone" device to the rest of the system) — this is a driver-design question, not something the product pages answer, and is exactly the kind of design-surface question README.md's "Ambient-mic presence layer" section (line 150-153) already marks as not-yet-designed.
- Sound Event Detection Module D1's firmware openness and precise interface (I2C vs UART vs Grove) — not documented on the page in this pass.
- Whether the un-located "ReSpeaker 4-Mic Array" (circular, no audio-out, Grove-only) SKU named in Seeed's Product Guide is still sold under a different URL — not resolved.
- No independent (non-vendor) benchmark of DoA angular accuracy or VAD false-positive rate for any SKU was found in this pass — treat vendor specs as vendor specs, same caution as the smart-ring recon's accuracy-claim treatment.

## Sources

- https://www.seeedstudio.com/respeaker-series — landing page, current series roster (fetched via curl + WebFetch)
- https://wiki.seeedstudio.com/respeaker/ — series overview, links to per-product wiki + store pages
- https://wiki.seeedstudio.com/ReSpeaker_Product_Guide/ — comparison page naming legacy SKUs (Core v2.0, 4-Mic Linear Kit, 6-Mic Circular Kit, 4-Mic Array no-audio variant)
- https://www.seeedstudio.com/respeaker-clip-wearable-ai-recorder.html — Clip specs, price ($75.90/$72.90), sku 100020126
- https://www.seeedstudio.com/reSpeaker-Flex-XVF3800-Circular-4-p-6737.html — Flex Circular specs, price ($57.99/$51.99), sku 100005504
- https://www.seeedstudio.com/reSpeaker-Flex-XVF3800-Linear-4-with-XIAO-ESP32S3-p-6736.html — Flex Linear+XIAO price ($63.99/$58.99), sku 100026178
- https://www.seeedstudio.com/ReSpeaker-XVF3800-USB-Mic-Array-p-6488.html — XVF3800 USB specs (4-mic, AEC/AGC/DoA/VAD/beamforming/noise-suppression, 5m/360°, I2S+USB), price ($60.99/$54.99), sku 101991441
- https://www.seeedstudio.com/ReSpeaker-XVF3800-USB-4-Mic-Array-With-Case-p-6490.html — cased variant, $59.90, sku 114993701
- https://www.seeedstudio.com/ReSpeaker-XVF3800-With-Case-XIAO-ESP32S3-p-6628.html — cased+XIAO variant, $64.90, sku 114993702
- https://www.seeedstudio.com/ReSpeaker-Lite-p-5928.html — Lite specs (XMOS XU316, 2 mics, -26dBFS, $24.90), sku 107990273
- https://www.seeedstudio.com/ReSpeaker-2-Mics-Pi-HAT.html — Pi HAT specs (2 analog mics, WM8960, VAD/DoA/KWS, 3m radius), price ($13.99/$11.99), sku 107100001
- https://www.seeedstudio.com/Sound-Event-Detection-Module-D1-p-6652.html — D1 specs (5-class sound-event detection, ESPHome/HA native), price ($18.90/$17.90), sku 100049596
- https://www.seeedstudio.com/ReSpeaker-USB-Mic-Array-p-4247.html — Mic Array v2.0/XVF3000 specs + price ($70.99/$60.99), sku 107990193
- https://www.seeedstudio.com/ReSpeaker-Core-v2.0-p-2653.html — confirms 301 redirect to unrelated product = EOL signature
- https://www.seeedstudio.com/ReSpeaker-4-Mic-Linear-Array-Kit-for-Raspberry-Pi.html — confirms "Discontinued" store badge, $29.90 list price retained
- https://www.seeedstudio.com/ReSpeaker-6-Mic-Circular-Array-Kit-for-Raspberry-Pi.html — confirms "Discontinued" store badge, $39.90 list price retained
- https://github.com/respeaker — vendor GitHub org, pinned-repo list (`seeed-voicecard` ALSA driver, `respeaker_python_library`, `respeakerd`, `get_started_with_respeaker`)
- https://github.com/respeaker/reSpeaker_XVF3800_USB_4MIC_ARRAY — repo root README + directory structure; GitHub API used directly to confirm `xmos_firmwares/usb` contains only precompiled `.bin` DFU images (no source), `python_control/` contains `respeaker_get_doa.py` + `xvf_host.py` as plain Python source, repo has no declared license, 61 stars, last pushed 2026-08-14
- https://github.com/formatBCE/Respeaker-XVF3800-ESPHome-integration — community-maintained ESPHome integration for XVF3800, cited via WebSearch result title (not independently fetched — [single-source])
- https://github.com/Seeed-Studio/reSpeaker_Clip — vendor-published Clip firmware, Zephyr RTOS / nRF5340+nRF7002, Apache-2.0, cited via WebSearch synthesis (not independently fetched — [single-source])
- ~/sseed-presence/README.md — this repo's own "rich presence" framing + existing ReSpeaker one-liner + design-surface sketch (read first, per brief)
- ~/sseed-presence/notes/2026-09-13-smart-rings-cfw-scope.md — reference report for structure/depth (read second, per brief)
