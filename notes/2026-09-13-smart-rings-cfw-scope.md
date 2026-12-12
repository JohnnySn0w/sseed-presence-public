# Smart-ring CFW/mod scope — 2026-09-13

> **2026-09-21 correction:** COLMI's [R09 specifications](https://www.colmi.info/products/colmi-r09-smart-ring) list **Realtek RTL8762 ESF**. The RF03 inference below is superseded; shared client/protocol support does not establish silicon compatibility. The owned ring still needs hardware/firmware identification. Current CFW work and read-only tooling: [tools/colmi](../tools/colmi/README.md). Historical research below is retained as originally recorded.

**Scope note:** mid-research the dispatcher narrowed the ranking axis to the operator's actual use case — skin-temperature-as-ANS-proxy (mood-ring mechanism: peripheral vasodilation tracks sympathetic/parasympathetic tone), with HRV as a secondary signal. Ranking below reflects that pivot, not raw CFW-hackability. The AliExpress keyword ask is preserved throughout.

## Summary

Yes — the **Colmi R09** is the top pick, and no custom firmware is required to get there. Its stock BLE protocol already exposes skin temperature at 0.1°C resolution (30-min historical granularity, plus live streaming while connected) alongside HRV (RMSSD), fully reverse-engineered and consumed by two independent open-source clients and Gadgetbridge. The R02/R03 (BlueX RF03 chipset) remain the deepest CFW target in the ring space generally, but they have **no confirmed physical temperature sensor** — good for HRV, wrong ring for the temp-ANS use case.

## Top candidates (ranked)

### 1. Colmi R09 — temperature + HRV over stock BLE, no CFW needed
- **Aliases/price:** sold as "COLMI R09," "R09 Smart Ring," often bundled "with charging case"; ~$18–50 on AliExpress depending on promo/seller ([listing](https://www.aliexpress.com/item/1005008040972026.html), [£18 review](https://neilzone.co.uk/2025/06/initial-thoughts-on-a-18-colmi-r09-smart-ring-and-gadgetbridge/)).
- **Chipset:** presumed BlueX RF03-family Cortex-M0 BLE SoC — **EXTRAPOLATED FROM** shared protocol/driver lineage with the teardown-confirmed R02/R03 (both community R09 clients subclass `colmi_r02_client.client.Client`: [dm94/colmi-ha](https://github.com/dm94/colmi-ha), [stansz/smart-ring](https://github.com/stansz/smart-ring)). No independent R09-specific teardown/BOM was found — the physical temperature-sensor part number (dedicated NTC thermistor vs. SoC die-temp) is unconfirmed.
- **Temp sensor over stock BLE (the load-bearing finding):** Colmi's own BLE protocol defines `NotifyType.Temperature = 5` under command 115 ([colmi.puxtril.com/commands](https://colmi.puxtril.com/commands/), reverse-engineered from QRing, primary protocol doc — though this doc leaves the byte layout as TODO). Two independent open-source implementations have since decoded it in full:
  - `stansz/smart-ring`'s [`temp.py`](https://github.com/stansz/smart-ring/blob/main/collector/protocol/parsers/temp.py): historical big-data blocks (48 half-hourly samples/day, up to 8 days on-ring) decode as `°C = raw_byte/10 + 20`; **live** notify packets (cmd 115, type 5) decode as `°C = uint16_raw/100.0`, pushed unsolicited during a sustained BLE connection.
  - `dm94/colmi-ha` — a Home Assistant integration exposing a `SensorDeviceClass.TEMPERATURE` entity from the same protocol ([sensor.py](https://github.com/dm94/colmi-ha/blob/main/custom_components/colmi_r09/sensor.py)).
  - Gadgetbridge ships production R09 temperature support in nightly builds (stable 0.83.1 had a sync bug, fixed in nightly + a "enable temperature measurement" toggle) — [Codeberg #4491](https://codeberg.org/Freeyourgadget/Gadgetbridge/issues/4491).
- **HRV:** command 57 is separately documented (indexed array response, 12–13 byte HRV payloads) on the same [protocol doc](https://colmi.puxtril.com/commands/); `dm94/colmi-ha` exposes it as a sensor entity too.
- **CFW mechanism:** not needed for temp/HRV extraction — stock firmware + reverse-engineered BLE. If deeper access is ever wanted, the RF03-family CFW path exists (see #2) — **EXTRAPOLATED**, not verified against R09 hardware specifically.
- **Accuracy:** no independently-verified accuracy study found. Vendor/reseller product pages claim "≥89% correlation" vs. oral thermometers; I could not locate the underlying study — treat as **[weak]** marketing copy, not a citation.
- **AliExpress keywords:** `COLMI R09`, `COLMI R09 smart ring body temperature`, `R09 smart ring ovulation`, seller "ColMi Official Store."

### 2. Colmi R02/R03 (BlueX RF03 variant only) — deepest CFW base, but no temp sensor
- **Aliases/price:** R02/R03, ~$7–20 on AliExpress; sold under dozens of rebadges (see keyword section below).
- **Chipset:** BlueX Micro RF03, Cortex-M0 BLE SoC, teardown-confirmed with datasheet match — HR sensor VCare VC30F, accelerometer STK8321 ([atc1441/ATC_RF03_Ring](https://github.com/atc1441/ATC_RF03_Ring), 499 stars, GPLv3).
- **Community tooling:** the deepest in the whole ring space — atc1441 ships full custom firmware + a browser-based OTA writer + documented SWD pads (P00=SWCK, P01=SWD); at least 5 independent Python clients exist ([tahnok/colmi_r02_client](https://github.com/tahnok/colmi_r02_client), 660 stars; [audrebytes/colmi](https://github.com/audrebytes/colmi); [jonas-werner/ring-health-tracker](https://github.com/jonas-werner/ring-health-tracker); [lachlanmcalpine/colmi-ring](https://github.com/lachlanmcalpine/colmi-ring) — measured a 352 Hz real accelerometer ceiling against a 2 kHz datasheet claim); Gadgetbridge has "highly supported" status ([gadgetbridge.org/gadgets/wearables/rings/yawell](https://gadgetbridge.org/gadgets/wearables/yawell/)).
- **CFW mechanism:** BLE-OTA via atc1441's writer tool (no disassembly), or SWD if full flash access is wanted.
- **Temp/HRV surface:** **no temperature sensor confirmed** — grepped for "temp" across three independent client codebases (tahnok, audrebytes, jonas-werner); zero hits, and jonas-werner's metrics table (which does include `biometric_hrv_rmssd` at 30-min granularity) has no temp row. HRV **is** exposed over stock BLE (same command-57 protocol as R09).
- **AliExpress keywords:** `COLMI R02`, `COLMI R03`, "smart ring RF03," or any of the ~25 rebadge names below — R02/R03 rank #2 here specifically because they lack the temp sensor the operator needs, despite being the strongest CFW target.

### 3. Colmi R10 / R11 / R12 — newer models, addendum recon 2026-09-13 (the operator) — **CORRECTED 2026-09-13 T~06:20Z per the operator**

**⚠️ MAJOR CORRECTION LANDED 2026-09-13 T~06:20Z:** The initial R10/R11 write-up below claimed temperature-sensor presence based on an Amazon listing spec block. **Direct verification against the VENDOR PRODUCT PAGES (colmi.info) confirms R10, R11, and R12 all LACK a temperature sensor** — vendor-official sensor list on all three is only STK8321 accelerometer + Vcare VC30F HR. Only R09 in the current line has temperature (vendor page: *"Equipped with a new temperature sensor, the R09 goes beyond traditional health tracking to monitor your body temperature."*). The Amazon "body temperature" spec-block copy for R10 was overstated marketing — same failure-mode class as this session's earlier Wi-Fi + moderobot-official + rebadge-risk retractions (fourth of the session; unverified marketing copy vs. vendor primary source). **Revised recommendation: R09 is the buy for the temp+ANS use case. R10/R11 stay in the report as candidates for input-surface-only work where temp isn't needed.**

Original write-up (kept intact so the correction chain is visible):

- **R10** — newer than R09, same temp+HR+SpO2+stress feature set, wider size range (21 options), premium charging case bundled. **Chipset verified as Realtek RTL8762 ESF** ([Amazon listing spec block](https://www.amazon.com/COLMI-R10-Smart-Health-Temperature/dp/B0HCWJH3DY)), STK8321 accelerometer, Vcare HR sensor. **Gadgetbridge production support present** ([Yawell/Colmi Gadgetbridge page](https://gadgetbridge.org/gadgets/wearables/yawell/) — "Users can connect their R10 ring with their phone and synchronize the data"). Landmine reframe: the RTL8762 chipset is a landmine when it silently substitutes for RF03 under R02/R03 branding (no community tooling on that path); on R10 it is the OFFICIAL and community-supported chipset. Different situation, same chipset.
- **R11** — R10 hardware + **rotating outer band designed as an anti-anxiety spinner / fidget** ([Colmi lineup comparison page](https://colmi.store/blogs/product-comparisons/complete-colmi-smart-ring-lineup-compared-r02-to-r12)). Gadgetbridge notes R11 as "mostly same hardware as R10" ([Codeberg #4711](https://codeberg.org/Freeyourgadget/Gadgetbridge/issues/4711)). SSEED-presence angle: the spinner is a genuine INPUT surface — parallels MoniCard's physical buttons + gesture inputs on the input axis.
- **R12** — newest in the line — adds **display + touchpad built into the ring**, gesture-navigation of health stats ([R12 product page](https://www.colmi.info/products/colmi-r12-smart-ring)). Direct interaction surface. Gadgetbridge community support still in-development ([Codeberg #4711](https://codeberg.org/Freeyourgadget/Gadgetbridge/issues/4711) covers R11/R12 together). Earlier-adopter risk vs. R10. **⚠️ R12 DROPPED THE TEMPERATURE SENSOR** — verified 2026-09-13 by direct fetch of Colmi's own R12 product page: HR + SpO2 + sleep + sports tracking listed, NO body/skin temperature, NO ovulation tracking. Spec-sheet block the operator sent shows chipset RTL8762 ESF + accelerometer ST LIS2DOC + HR sensor Vcare VC30F-S but no temperature-sensor line. Chipset upgrade (LIS2DOC over R10's STK8321 accelerometer; VC30F-S over R10's VC30F HR sensor) is real, but the display+touchpad space cost the temp sensor. **R12 is not the ring for temp+ANS use case regardless of the display+touchpad interest.** Best-fit for input-surface-only work if temp isn't wanted.
- **Vendor "same PCB" claim** ([Colmi lineup page](https://colmi.store/blogs/product-comparisons/complete-colmi-smart-ring-lineup-compared-r02-to-r12) — "all these models share the same electrical components, PCB, and Bill of Materials, with differences limited to the model name and product appearance"). Treat as marketing, not evidence: the report's own R02/R03 grep-finding (zero temp parsers across three independent client codebases) directly contradicts a shared-PCB claim. Most-likely reconciliation: the R02/R03 RF03 variant has no temp sensor; the R09/R10/R11/R12 RTL8762 line does; vendor conflates the family for marketing consolidation.

**For the operator's use case (temp + ANS proxy), recommendation ordering (revised 2026-09-13 T~06:20Z post-VENDOR-PAGE-verify of all four rings):**
1. **R09** — the ONLY current Colmi ring with a body-temperature sensor per vendor's own product page. Stock BLE exposes 0.1°C temp (30-min historical + live streaming) + HRV via reverse-engineered protocol; three independent open-source clients + Gadgetbridge production support. This is the buy for temp+ANS.
2. ~~R10~~ / ~~R11~~ / ~~R12~~ — **ALL DROPPED** for this use case: verified via colmi.info product pages 2026-09-13, none have a temperature sensor. Amazon listings that claimed R10 "body temperature" were overstated marketing (fourth of this session's four unverified-marketing-copy retractions — vendor spec pages are the reliable source-of-truth, not third-party listing copy). R10/R11 remain candidates ONLY for input-surface-only work where temp isn't needed; R11's rotating spinner is the interesting input surface if that becomes a separate arc.

**Original DECISIONS chain preserved above; R10-R12 rank inserted here without disturbing #1/#2 slots (R09 stays top pick under original recon; R10-R12 reset ordering per this addendum). Justifies-via: dispatcher-requested addendum (the operator) is a scope-expansion, not a rewrite — original report body kept intact, addendum layered on top so the recon-timeline is legible.**

### 4. Colmi R06 — worth a look, temp status unconfirmed
Marketed with stress/HRV via the same QRing ecosystem and Gadgetbridge-supported under the shared Colmi driver family ([Codeberg #3896](https://codeberg.org/Freeyourgadget/Gadgetbridge/pulls/3896)). No community client I found documents a working temperature parser for R06 specifically (unlike R09). **Could not determine** whether R06 units carry the physical temp sensor or whether it's just unparsed. Don't treat as equivalent to R09 without direct verification.

## Off-list / worth naming

- **Dialog SR08 (LED-display ring):** full custom firmware exists ([atc1441/ATC_SR08_Ring](https://github.com/atc1441/ATC_SR08_Ring), pure OTA via SUOTA, Dialog DA14585) — but no temperature or HRV sensor documented at all. Wrong use case; drop.
- **nRF52-based rings (e.g. VWAR R8):** the chipset family with the *best* theoretical toolchain (Nordic SDK, SWD, community precedent from other nRF52 wearables) is a dead end in practice — firmware images are cryptographically signed, and community reports describe the collision search as computationally infeasible ("takes more time than the universe exists") ([espruino discussion #3354](https://github.com/orgs/espruino/discussions/3354)). SWD pads have been located on at least one unit, but that only gets you a firmware *dump*, not a flash. No temp/HRV tooling found for this family either.
- **RTL8762-variant "Colmi R02/R03":** same model **name**, different silicon — sold interchangeably on AliExpress under identical-looking listings. Not supported by Gadgetbridge or any RF03-targeting tool ([Codeberg #4393](https://codeberg.org/Freeyourgadget/Gadgetbridge/issues/4393)). This is the sharpest landmine in the space: you can order what looks like the exact hackable ring and get silicon with zero community coverage.
- **Oura / RingConn / Ultrahuman-class premium rings:** no public teardown or CFW community work found for these. Not really "AliExpress keyword" territory in the CFW sense — dropped for lack of evidence rather than asserting they're unhackable.

## Notes on landscape

- **Rebadge chaos is real and severe.** atc1441's own ring-ID list for the RF03 chipset alone: R01–R10, VK-5098, MERLIN, Hello Ring, RING1, boAtring, TR-R02, EVOLVEO, GL-SR2, Blaupunkt, KSIX RING, iGET, Kogan, OneRing SR01, BOK, 9FSM, STF, Newgen, SSR, SEEKEN, MXSR ([Known_BLE_OEM_Ring_Names.txt](https://github.com/atc1441/ATC_RF03_Ring/blob/main/Known_BLE_OEM_Ring_Names.txt)). Same factory hardware, dozens of storefronts. Model name alone is not a reliable purchase signal — chipset + protocol compatibility is.
- **Chipset landscape:** BlueX Micro RF03 dominates sub-$30 AliExpress rings and has the most community tooling by a wide margin. Dialog DA14585 shows up in display-feature rings. Realtek RTL8762 is a silent alternate SKU under identical branding — the "looks the same, isn't" trap above.
- **No JieLi overlap found.** Despite JieLi (AC69xx/AC63 series) dominating the ebadge/earbud space, no smart ring using a JieLi chipset turned up in this research — the ring space runs on a different chipset lineage (BlueX/Dialog/Realtek/Nordic) than the ebadge side. **Could not determine** whether this is a real market gap or a search-coverage gap.
- **Accuracy validation is thin industry-wide.** No independently-verified (non-vendor) accuracy study for Colmi skin-temp was found anywhere in this pass. Treat any ring's temp accuracy as unverified until the operator validates it himself against a reference thermometer.

## DECISIONS

- Ranking axis reordered to temp-sensor-fidelity > stock-BLE-egress > HRV > CFW-leverage, per the dispatcher's mid-task pivot — serves the ANS-tracking arc-intent (temperature as a mood-ring/ANS proxy) — justifies via P3 (decisions trace to the stated priority order; ranking is not my invention, it restates the brief).
- Treated "stock protocol already exposes the needed sensor via reverse-engineered BLE, no firmware replacement required" as a valid #1 answer even though it under-delivers on the original "CFW" framing — justifies via the dispatcher's explicit reframe ("if stock BLE exposes it, CFW may not even be necessary"); this is goal-neutral scope-fidelity, not a hedge.
- Marked the R09-BlueX-RF03-chipset-family link as EXTRAPOLATED rather than fact — no independent R09 teardown/BOM was found; only protocol/driver-code lineage is confirmed. Justifies via the hard rule against unsupported assertions (this session has had two prior retractions; a third was to be avoided).
- Excluded the "89% correlation to oral thermometer" accuracy claim from the R09 candidate's core facts, surfaced it only as a flagged, unverifiable vendor-marketing line — justifies via citation discipline (source was a reseller product page, not a locatable peer-reviewed study).
- Dropped Oura/RingConn/Ultrahuman from detailed off-list treatment (one line each) rather than speculating about their internals — justifies via "don't speculate past evidence" (no teardown/CFW community work found for any of them).
- Did not pursue JieLi-ring existence beyond one direct search pass — time-boxed given no positive hits and a 500–1500 word budget; flagged as a real open question rather than asserting absence definitively.

## Sources

- https://github.com/atc1441/ATC_RF03_Ring (+ README, Known_BLE_OEM_Ring_Names.txt)
- https://github.com/atc1441/ATC_SR08_Ring
- https://github.com/tahnok/colmi_r02_client
- https://tahnok.github.io/colmi_r02_client/colmi_r02_client.html
- https://github.com/audrebytes/colmi
- https://github.com/jonas-werner/ring-health-tracker
- https://github.com/lachlanmcalpine/colmi-ring
- https://github.com/dm94/colmi-ha
- https://github.com/stansz/smart-ring (+ collector/protocol/parsers/temp.py)
- https://github.com/patmorli/colmi-r09-smart-ring
- https://colmi.puxtril.com/ , https://colmi.puxtril.com/commands/ , https://colmi.puxtril.com/bigdata/ (Puxtril/colmi-docs)
- https://gadgetbridge.org/gadgets/wearables/yawell/
- https://codeberg.org/Freeyourgadget/Gadgetbridge/issues/4491 (R09 temperature)
- https://codeberg.org/Freeyourgadget/Gadgetbridge/issues/4393 (RTL8762 vs RF03 hardware split)
- https://codeberg.org/Freeyourgadget/Gadgetbridge/pulls/3896 (R02/R03/R06 support)
- https://github.com/orgs/espruino/discussions/3354 (nRF52 rings, signed-firmware wall)
- https://data-henrik.de/2026/08/analyzing-colmi-smart-ring-data/
- https://sakshambhutani.xyz/hacking/2_hacking/ ($7 generic ring, RTL8762 suspected)
- https://blog.smittytone.net/2025/04/09/hoard-of-the-rings-colmi/
- https://tedium.co/2024/11/08/colmi-r02-hacker-ring-review/
- https://hackaday.com/2025/03/04/cheap-hackable-smart-ring-gets-a-command-line-client/
- https://neilzone.co.uk/2025/06/initial-thoughts-on-a-18-colmi-r09-smart-ring-and-gadgetbridge/
- https://www.aliexpress.com/item/1005008040972026.html (R09 listing, price reference)
