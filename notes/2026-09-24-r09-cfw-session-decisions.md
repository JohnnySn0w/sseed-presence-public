# R09 CFW session: decisions and reasoning (2026-09-24)

The operator-directed capture: record the discussion and the WHY behind each choice, not
just the facts. This is the decision-rationale layer; the detailed technical notes are
cross-linked at the bottom. Live collaborative session with the operator (Ghidra + chat),
2026-09-24 PM/evening.

## What we set out to do
Get raw PPG (and body temperature, and eventually an accel air-keyboard) off the Colmi R09 ring
directly, for SSEED / acct_exo biosignal capture, without the vendor cloud. Temperature came in
first (T-3974/T-3976, done). The evening's core was raw PPG (T-3973): resolve the RE, build the
patch, de-risk it, and decide how/whether to flash.

---

## Decision 1: pursue raw PPG via custom firmware (not by inverting the stock outputs)
**Choice:** build a CFW patch that emits the raw pre-VC30F optical PPG samples over BLE.

**Why raw PPG is worth it (the "golden layer" argument).** Raw PPG is the SOURCE waveform. HR,
beat-to-beat HRV, SpO2, respiration, vascular/morphology features, custom and future biomarkers,
and even a biometric fingerprint all DERIVE from it. Owning the raw waveform means computing any
of these at full resolution rather than being capped at the vendor's coarse aggregates. The stock
ring only exposes DERIVED, downsampled scalars (HR; 30-min HRV RMSSD; hourly SpO2; twice-hourly
temp).

**Why not just invert the stock outputs to recover raw?** We considered reversing the on-device
calcs. Rejected, because the forward transform is lossy and many-to-one:
- HR and SpO2 are scalars. Infinitely many waveforms give the same HR, so a single number cannot
  be inverted back to a signal. SpO2 is a red/IR ratio, same problem.
- HRV COULD in principle give the beat-to-beat interval series (the timing), which is most of what
  HRV/ANS analysis uses. So we CHECKED the ring's actual HRV format in the Gadgetbridge parser:
  it is a 30-minute AGGREGATE (one RMSSD-style byte per half hour), NOT an interval series. So
  there is no per-beat timing to harvest, let alone morphology.
- Conclusion: raw PPG is the only path to beat-to-beat timing and waveform shape. The inversion
  analysis CONFIRMED the CFW's value rather than replacing it.

## Decision 2: STREAM raw PPG, do not store it on-ring
**Choice:** the patch streams raw samples over BLE in live-capture windows; it does not store
them on the ring.

**Why.** Raw PPG is the high-rate waveform, on the order of MB/day even at modest sample rates.
The R09 has 512 KB of flash, most of it the two dual-bank OTA images; the history region is tens
of KB. Even one minute of 25 Hz raw is roughly 180 KB, already past the whole history region. So
on-ring storage of raw is infeasible in kind, not just tight. The stock store-and-forward model
works for the PROCESSED metrics precisely because they are sparse downsampled scalars. Therefore
raw is a live-capture-window thing (connect, stream seconds to minutes, disconnect), and the
all-day store-and-forward path is for the processed metrics (that is T-3977). If all-day RAW
coverage is ever wanted, the only route is bigger CFW: compute a feature from short raw bursts
on-device and store THAT like temp. Most raw-PPG value comes from short windows, so we start there.

## Decision 3: flash a SECOND (sacrificial) R09, not the daily ring
**Choice:** The operator buys a second R09 and we flash the custom firmware on THAT, keeping his daily
ring stock as the known-good backup.

**Why (risk reasoning).** The patch is untested; you cannot test it without flashing. Two failure
modes:
1. Image rejected. Very unlikely: the payload SHA is verified and the OTA is dual-bank, so a
   rejected image simply does not activate and the old bank keeps running. Safe.
2. Image boots but breaks BLE. The real risk. On a unit with no recovery wires this soft-bricks it.
Flashing the daily ring would risk losing the data-history ring. A cheap second R09 is an
acceptable loss in the worst case. The wire-recovery net (SWD / ROM-UART) is turnkey-planned but
not physically stood up; for a SACRIFICIAL unit we accept a first BLE-DFU attempt without wires
(worst case is one cheap ring). The recovery net becomes relevant to rescue that unit, or before
we ever touch the daily ring. Flashing stays RESERVED: The operator present + explicit go, once the
second ring arrives.

## Decision 4: how we got confident the hook will not break BLE (de-risk method)
The operator asked directly whether static analysis could verify the hook is safe before flashing. The
evidence, all offline:
- **Static register/stack:** the injected stub is AAPCS-clean. It preserves r4-r7, returns to the
  instruction after the hooked call, and runs the displaced timestamp call so the HR path is
  unchanged. No caller state corrupted.
- **The send self-gates on connection:** the firmware's own A1-send (FUN_0082c8ac) checks
  FUN_0082bc66 first, which passes only when the BLE state byte is 0x02 (connected). So our emit
  is a no-op when disconnected and never touches the TX ring at the wrong time. The
  disconnected-break risk is nil BY CONSTRUCTION.
- **Emulation proof:** ran the stub on a Unicorn ARM emulator against the real firmware bytes;
  it emits exactly the right a1-06 packet (with the firmware's own checksum), preserves r4-r7,
  runs the timestamp call, and returns cleanly.
- **Memory/stack calcs:** the patch adds about 100 bytes to the deepest PPG-tick call path
  (computed from the function prologues), tiny against any plausible RTOS task stack (512 B to a
  few KB). Streaming means about zero on-ring storage cost.
- **Residual, cannot prove offline:** timing/stack under live load, and BLE congestion during wear
  (the emit fires every PPG frame while connected). The sacrificial-ring smoke test measures these.

**Why we DEFERRED building a raw-on gate.** A gate (emit only when explicitly enabled) would make
the flashed ring byte-identical to stock until opt-in, the strongest possible safety. But building
it blind means guessing a flag + control-command mechanism before we know the real PPG frame rate.
The connection-guard already covers the disconnected case, and the sacrificial ring lets us MEASURE
congestion cheaply. So: measure first, add the gate if it congests, and definitely before the daily
ring. Do not over-engineer a gate blind.

## Biosignal value assessment (why this is worth the effort)
- **Biometric identification:** the raw PPG WAVEFORM is a genuine biometric (its shape is set by
  vascular geometry, individual-specific); PPG identification / continuous auth are well-studied.
  The coarse aggregates are weak identifiers. Two implications: an OPPORTUNITY (continuous auth for
  the acct_exo from a worn ring) and a PRIVACY point (the raw stream is biometric-PII grade, so it
  must stay local, which is already the SSEED design). This is one more reason raw is golden.
- **Clinical significance of the coarse metrics at current coarseness:** trend/screening-grade, not
  diagnostic, and not "just to have." Temp (twice-hourly, 0.1 C) is the strongest: circadian, cycle,
  and illness-onset TRENDS are real (it is why the R09 has the sensor). HRV as a 30-min aggregate is
  a validated recovery/readiness/stress proxy (what Oura/Whoop sell), good for trends; the coarseness
  loses finer beat-to-beat detail. Hourly SpO2 min/max is screening-grade for nocturnal desaturation
  (apnea). Sleep staging is gross-pattern only. Net: genuinely useful as continuous personal context
  and state signals, not a medical device. (Not medical advice.)

## Product goals + derivative metrics (the operator)
The operator named what he actually wants OUT of the CFW (this frames the whole arc):
1. **Sleep testing** (better than stock consumer staging).
2. **Focus / attention tracking** while trying to focus, the job his old **mood ring** did.
3. An **R12 (has a display) also worn + CFW'd to show a live CNS-activation metric** on-screen.
He also floated a tangent: multiple rings for 3D hand tracking (flagged as extremely tangential).

**Derivative metrics we can compute** from the raw signals:
- From raw PPG: full-resolution HRV (RMSSD/SDNN/LF-HF, vs the stock 30-min aggregate), respiration
  rate (PPG amplitude/baseline modulation), perfusion index (AC/DC = peripheral vasoconstriction /
  sympathetic tone), pulse-wave morphology (vascular tone proxies), SpO2.
- From temp: skin-temp trend + vasoconstriction (cognitive load/stress cool the fingers, exactly
  the mood-ring mechanism).
- From accel: movement, rest/active, tremor.

**Mapping to the goals, with honest limits:**
- **Sleep testing = strong yes.** Night-long HRV + respiration + HR dips + accel-movement +
  temp-circadian is a real upgrade over stock accel+HR staging; apnea screening from respiration +
  SpO2 desaturation. The most clinically meaningful win.
- **Focus / CNS activation = yes, as an AROUSAL index, a proxy for focus.** HRV
  (parasympathetic/sympathetic balance) + perfusion + skin temp give a robust sympathetic-activation
  metric. Honest boundary: autonomics measure AROUSAL cleanly; focus/attention is a cognitive state
  that correlates with arousal but is not identical (true attention needs EEG). So the deliverable
  is a CNS-activation index flagging drowsy (under-aroused) vs stressed (over-aroused) vs the
  calm-engaged zone, a strong practical proxy for "locked in." Real-time note: HRV needs a 1-5 min
  rolling window, so the R12 display shows a smoothed rolling gauge, not an instantaneous value.
- **Mood = partial.** Autonomics give the AROUSAL axis well but NOT valence (a racing heart is
  excitement or fear; the signal cannot disambiguate). Arousal yes, full good/bad mood no, without
  added context.
- **R12-with-display = coherent + same CFW foundation.** CFW the R12 to compute + show the rolling
  CNS-activation index. Reuses the R09 raw-PPG CFW machinery.
- **Multi-ring 3D hand tracking (tangent) = gross yes, precise no.** Multiple IMUs give gross pose /
  gestures, but precise 3D position drifts fast on accel-only (no absolute reference, double-
  integration drift); would need gyros + an external anchor. Parked as a much bigger, separate idea.

**Why this matters for the arc:** the product is the DERIVED index (sleep report, CNS/focus gauge),
and raw PPG is the substrate that makes the good versions of those possible. It also confirms the
R12 is a natural second CFW target (display + same chip family), and that the same raw-emit CFW
pattern serves R09 (capture) and R12 (capture + on-device display).

## Decision 5: the air-keyboard will be TAP-TYPING (per the operator's reference repo)
**Choice:** adopt the approach in the operator's reference `github.com/lachlanmcalpine/colmi-ring`, not
the tilt-cursor idea from my first-pass survey.

**Why.** The reference is authoritative for what the operator wants, and it is a mature, well-executed
system: finger-TAP typing, where a CNN detects tap onsets + classifies which key, segmentation
splits taps into words, and a whole-word decode against a 50k dictionary plus a language-model
re-rank resolves ambiguity ("structurally cannot misspell"; ~86% top-1 / 95% top-5). My survey had
recommended tilt-to-select + tap-click as the most robust accel-only design with no CFW; the
reference is a stronger, higher-throughput target and is the one the operator chose, so we align to it.

**The load-bearing correction:** tap-typing needs HIGH-RATE raw accel (the reference measures ~352
Hz and gets it by BYTE-PATCHING the firmware on the SAME RTL8762E chip as our R09). So the
air-keyboard DOES need CFW, correcting my earlier "no CFW" (that was true only for basic low-rate
accel reading via the stock A10404 -> A103 stream). This means the air-keyboard rides the SAME CFW
foundation as raw PPG: the toolchain built this session (r09_build_rawppg.py hook+stub builder,
r09_dfu_flash.py, r09_emulate_stub.py) is the machinery to add a high-rate raw-accel emit. One CFW
image could carry BOTH a raw-PPG emit and a high-rate raw-accel emit. So the raw-PPG CFW investment
pays off twice: it is the foundation for both the biosignal capture and the air-keyboard.

## Drain-test design + the adv-broadcast idea (the operator)
**Baseline-first drain test (control).** Establish a stock-FW drain watermark, then measure
post-CFW drain; the delta is the PPG-emit cost. The operator's hypothesis (not meaningfully different)
is correct: the PPG sensor is already on during HR measurement, so the patch adds only the 16-byte
a1-06 notifications; at the SAME connection + HR state, stock vs CFW drain differs negligibly.
Method: **no Android VM needed.** `r09_ppg_capture.py --trigger-hr` drives realtime HR (CMD 0x1e)
over BLE and reads battery before/after, so the SAME tool gives baseline (stock FW, 0 a1-06 packets,
real drain) and treatment (post-CFW). Apples to apples, only the FW changes. The baseline can be
captured NOW on the current stock ring (no flash), needs the ring in BLE range (laptop strong,
the lab VM marginal). Caveat: continuous connected + HR streaming drains far more than the ring's normal
mostly-disconnected idle; that is the cost of live capture, not the patch, hence short windows for
real use.

**PPG in the BLE advertisement (connectionless broadcast).** A CFW could stuff PPG into the adv
manufacturer-data field so any scanner reads it with no pairing. Assessment:
- POWER (the appealing part): advertising is the ring's normal low-power mode, so piggybacking on
  adv can drain LESS than maintaining a connection. Directly helps the drain concern.
- BANDWIDTH (the limit): adv payload is small (~20-26 B legacy; BLE 5 extended adv more, but bigger/
  faster adv costs power) and the adv interval caps throughput. So it fits downsampled PPG, periodic
  samples, or a derived metric (the CNS-index), NOT the full high-rate raw waveform (needs the
  connected stream's bandwidth).
- PRIVACY (the flag): broadcasting raw PPG in the clear broadcasts a biometric to any scanner (PPG
  is a fingerprint); an adv biosignal beacon wants payload encryption, whereas a bonded connection
  is private by default.
- Conclusion: two modes for two jobs. Adv-broadcast = a low-power derived-metric / downsampled
  beacon (ideal for an always-on CNS-index on minimal battery); connected stream = full-rate raw.

## Net state at end of session
- Raw-PPG CFW: RE resolved, patch built + offline-verified, DFU flasher built + verified, hook
  safety proven offline. Parked on the operator's incoming second R09; flash reserved.
- Temperature: read (T-3974) + BLE enable (T-3976) done.
- Metrics -> Postgres (T-3977): all 5 decoders built + self-tested; live sync pending a session.
- Air-keyboard (T-3975): direction chosen (tap-typing per the reference); needs a live accel rate
  measurement and, if stock is too slow, the CFW accel-rate emit.

## Cross-links (the detail behind each decision)
- Raw-PPG RE + patch + flasher + safety proof: `notes/2026-09-24-r09-ghidra-cfw-plan.md`
- Metrics -> Postgres build-plan: `notes/2026-09-24-r09-t3977-metrics-pipeline-plan.md`
- Air-keyboard scoping + reference analysis: `notes/2026-09-24-r09-t3975-air-keyboard-scoping.md`
- Payload-SHA crack + custom-image recipe: `notes/2026-09-22-r09-sha-cracked-custom-image-recipe.md`
- Wire-recovery net game plan: `notes/2026-09-22-r09-recovery-game-plan.md`
- Tools: `tools/r09_build_rawppg.py`, `tools/r09_dfu_flash.py`, `tools/r09_emulate_stub.py`,
  `tools/r09_temp.py`, `tools/r09_raw_accel.py`, `tools/colmi/r09_metrics.py`
