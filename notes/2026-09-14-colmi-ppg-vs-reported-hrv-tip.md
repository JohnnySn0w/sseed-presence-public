# Colmi rings — use the raw PPG stream, not reported HR/HRV (expert tip) — 2026-09-14

**Source.** Tip from Tan Gemicioglu ([@tangemicioglu](https://x.com/tangemicioglu)), shared on X on 2026-09-13. Credit and link only: the author's screenshots are not reproduced here.

> "For the Colmi rings, I'd highly recommend using the raw PPG stream rather than reported HR/HRV. We did some testing vs. ECG from Polar H10 and the HR was not great, but you can get decent accuracy if you apply better models to PPG."

## Why this matters for our plan

Our selected input device is the **Colmi R09** ([`2026-09-13-smart-rings-cfw-scope.md`](2026-09-13-smart-rings-cfw-scope.md)), now scoped to the **biometrics project** (personal-health ANS tracking; sseed-config **T-3659**, parent **T-3660**). The ANS read is **skin-temperature primary + HRV (RMSSD) secondary**, and the HRV leg currently relies on the ring's **stock-BLE reported HRV** (command 57, decoded by `dm94/colmi-ha` / `stansz/smart-ring`). Tan's tip is a direct caution on exactly that leg:

- **Skin-temperature (primary) — unaffected.** Temp is a separate sensor (NotifyType.Temperature=5, cmd 115), not PPG-derived. The tip is about HR/HRV only. The load-bearing signal for the mood-ring/ANS-proxy use case stands.
- **HRV / HR (secondary) — at risk.** The ring's *reported* HR/HRV tested "not great" against a Polar H10 ECG chest strap (the accepted consumer reference for HR/HRV validation). Conditioning biometrics logic on the ring's reported RMSSD may be building on an unreliable number.
- **Mitigation the tip points to:** capture the **raw PPG stream** and run our own HR/HRV extraction (better models) instead of trusting the on-device DSP.

## Open question this raises (do before relying on the HRV leg)

**Does the Colmi R09 stock BLE protocol expose a raw PPG stream, and at what sample rate?** The current research documents temp (cmd 115) and HRV (cmd 57) but NOT raw PPG. The `colmi_r02_client` lineage that R09 clients subclass has real-time/raw sensor modes in some forks, so confirm:

1. Whether R09 firmware streams raw PPG (green-LED samples) over stock BLE while connected.
2. The sample rate. HRV from PPG needs an adequate `fs` for usable inter-beat intervals (roughly >=25-50 Hz); consumer rings often stream at ~25 Hz or lower, which caps achievable HRV fidelity regardless of model quality.
3. If raw PPG is NOT exposed over stock BLE -> this becomes a CFW question (RF03-family path, a much bigger lift) or a different-ring question.

**Honest fallback if raw PPG is unavailable at a usable rate:** use the R09 for skin-temp (its reliable, load-bearing signal), treat its reported HRV as low-confidence / directional only, and source high-fidelity HRV from a chest strap (Polar H10) if the biometrics use case actually needs it.

## Follow-up finding (2026-09-14): is raw PPG actually reachable? (researched per the operator)

Checked the sibling R02/R03 reverse-engineering ecosystem (the lineage the R09 clients subclass). Answer: **raw PPG is reachable on the R02-family, but NOT via the documented computed-HR path, and a usable rate likely needs CFW.**

- **Mainline clients expose only COMPUTED real-time HR, not raw PPG.** `tahnok/colmi_r02_client` and the `colmi.puxtril.com/commands` doc list a real-time heart-rate command (cmd ID 30) returning processed integers (e.g. `[81, 81, 79, ...]`), plus historical HR (21), HRV (57), stress/pressure (55). None is a raw optical waveform — so the easy/documented path gives exactly the on-device-computed HR/HRV Tan flagged as poor.
- **Raw PPG exists via a raw-sensor mode** pioneered by Aaron Christophel (atc1441), who did the original R02 RE: a community `ring.py` logs raw accelerometer + PPG by sending commands that enable raw sensor streaming. `edgeimpulse/example-data-collection-colmi-r02` is a data-collection reference off the same capability.
- **Stock raw rate is the catch.** A modified firmware `R02_3.00.06_FasterRawValuesMOD.bin` exists specifically to raise the raw-value streaming rate — strong evidence that STOCK raw PPG is rate-limited below what good HRV needs, and that a usable-rate raw stream reconnects to the RF03-family CFW path already in [`2026-09-13-smart-rings-cfw-scope.md`](2026-09-13-smart-rings-cfw-scope.md). No independently-confirmed stock sample rate found (a generic PPG ~250 Hz was mentioned but not verified for this device).
- **R09-specific unknown (verify on arrival):** R09 clients subclass `colmi_r02_client`, but whether the R09 *firmware* exposes the same raw-sensor mode and accepts a FasterRawValues-style CFW is UNCONFIRMED — that work is documented for R02/R03 (BlueX RF03), and R09 is a different model/firmware. Verify by sending the R02 raw-sensor enable commands to the R09 when it arrives, or by finding an R09-specific raw capture.

**Net for the plan:** Tan is right not to trust reported HR/HRV; raw PPG is the answer and IS obtainable on this ring family, but the good-HRV path probably means CFW (the FasterRawValues mod), not stock BLE. So the HRV leg is a **CFW-gated capability, not a free one** — plan accordingly, or keep skin-temp (reliable, stock) as the primary ANS signal and treat HRV as a CFW upgrade / chest-strap job.

Sources: `tahnok/colmi_r02_client`, `colmi.puxtril.com/commands`, Aaron Christophel R02 RE (`ring.py` raw accel+PPG), `R02_3.00.06_FasterRawValuesMOD.bin`, `edgeimpulse/example-data-collection-colmi-r02`.

## "Better models" for raw PPG -> HR/HRV (researched per the operator)

**Tan's own research context.** See the author's homepage (https://tangemicioglu.com) for his published work. No published "better PPG model" was found there; his OpenRing Companion project (below) is the directly relevant one.

**The recipe (biggest lever first):**
1. **Accelerometer-aided motion-artifact removal.** Motion is the dominant PPG error source, and the Colmi raw stream carries 3-axis accel — exactly the input the classic accel-aided HR algorithms use (TROIKA, JOSS, WFPV, spectral/time-frequency trackers). Highest-value, lowest-complexity step.
2. **DL HR estimators.** KID-PPG (knowledge-informed DL for HR from smartwatch PPG, arXiv 2405.09559, 2024), CorNET, Deep-PPG — learn artifact rejection + robust HR.
3. **PPG foundation models (2025-26).** PaPaGei (first open-source PPG FM, ResNet1D + Mixture-of-Experts, 20M segments — strong on CLEAN clinical PPG, weak on noisy segments); **Pulse-PPG** (open, FIELD-trained on real wearable PPG -> more robust to motion/noise, the better fit for a cheap ring); AnyPPG (ECG-guided, 100k+ hrs); SIGMA-PPG. For a noisy consumer ring prefer field-trained over clinical-only, or fine-tune FM embeddings on your own labeled data.
4. **HRV needs more than a good model.** HRV requires accurate beat-to-beat IBI = high-fidelity systolic-peak detection + artifact rejection AND an adequate raw sample rate. This is where the CFW finding bites: stock Colmi raw rate is throttled (the FasterRawValues mod), which caps HRV fidelity regardless of model. Good HRV = adequate raw rate (likely CFW) + accel-based artifact rejection + an IBI/peak model.
5. **Ring-specific artifact.** Ring rotation changes the optical path and degrades accuracy ("Development of a Rotation-Robust PPG Sensor for a Smart Ring," 2025) — a fixed cheap ring sensor cannot fix this in hardware, so model it or expect noisier data than a wrist device.

Sources: Tan Gemicioglu homepage / OpenRing Companion; KID-PPG (arXiv 2405.09559); PaPaGei / Pulse-PPG / AnyPPG / SIGMA-PPG (2025-26 PPG foundation models); "Development of a Rotation-Robust PPG Sensor for a Smart Ring" (2025).

### Provenance: two papers the operator flagged (chased 2026-09-14) — neither is the "model" source

- **AppetiteCheck** (Tan Gemicioglu, Jas Brooks, Pedro Lopes, Tanzeem Choudhury — Tan's own tcVNS-for-eating paper, arXiv 2609.09700): measures HR + HRV via a **Polar H10 chest ECG @130Hz** (RMSSD, lnRMSSD, lnHF), NOT ring PPG. It is the SOURCE of Tan's "vs Polar H10 ECG" ground-truth basis (why he trusts the H10 and distrusts the ring's PPG HR), not a PPG-model paper. The "better models" are not in it.
- **PPG Earring** (Xue, Nissanka, Yan, Wang, Patel, Iyer — UW, NOT Tan; CHI 2025, doi 10.1145/3706598.3713856): ~92% valid HR during exercise vs Fitbit ~55%. The edge is largely the earlobe being a motion-stable, well-perfused site (a hardware/placement fix), not a novel model; exact pipeline unconfirmed (ACM paywalled). Not transferable to a fixed ring sensor whose site we cannot change.
- **Net:** neither is a "better PPG model for a ring." The models remain the general-literature ones above; for a fixed ring the dominant lever is accel-aided motion-artifact removal (the ring already streams 3-axis accel).

### Tan's OpenRing Companion — what's reusable (examined per the operator)

Checked `github.com/tangemicioglu/openring-companion` + the rest of Tan's GH/HF. It's the ONE relevant repo (his others: KiCAD plugin, music glove, BCI tutorial, agent tools — unrelated; HuggingFace `tgemicioglu` publishes no models/datasets). It's a local-first Android (Kotlin/Compose) dashboard for Tsinghua's **Tau-Ring** (not Colmi), reusing the Tsinghua HCI Lab OpenRing BLE layer.

**Directly useful as a template (not plug-and-play):**
- **Works from RAW PPG:** reconstructs **25 Hz red/IR/green PPG + accel + gyro + temp** from downloaded ring files, parses locally — confirms the raw-stream approach and pins a real consumer-ring raw rate at **25 Hz** (marginal-to-low for HRV, matching our concern).
- **Motion handling by window-SELECTION, not filtering:** picks the **"quietest 30-second window"** (via accel/gyro) and runs the model only on that. Simple, robust, and directly worth stealing for a Colmi pipeline — avoid the artifact rather than remove it.
- **On-device TorchScript models** compute HR, SpO2, respiratory rate, experimental BP locally (local-first/private). **HRV is NOT among the computed metrics** — consistent with 25 Hz raw PPG being marginal for HRV; reinforces that HRV is the hard leg.
- **Reusable code:** platform-independent ring parsing, connection reducers, score logic, hourly aggregation. **NOT reusable:** the models (compiled TorchScript, trained for Tau-Ring's sensor, opaque) and the BLE layer (Tau-Ring-specific).

**Net:** great architectural template (raw 25 Hz -> quiet-window select -> on-device model -> local-first) and the quiet-window trick is a free win, but the models are ring-specific + compiled, so not a drop-in for Colmi. For the model itself the general-literature options above still apply; the upstream Tsinghua HCI Lab OpenRing base is where Tau-Ring's model/training would live if we want to study that approach.

## Disposition

Recorded here (the canonical hardware-research home per the T-3659 scope-shift note). Caveat added to the README R09 input bullet; T-3659 annotated so the eval treats reported HRV as unverified. The raw-PPG-exposure check is the concrete next research step before any HRV-dependent design. Related: [`2026-09-13-smart-rings-cfw-scope.md`](2026-09-13-smart-rings-cfw-scope.md).
