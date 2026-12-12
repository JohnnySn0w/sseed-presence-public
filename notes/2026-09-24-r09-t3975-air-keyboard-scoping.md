# T-3975 scoping -- R09 accelerometer "air keyboard" (gravy, low priority)

Date: 2026-09-24. Owner: Agent_b. Ticket: T-3975 (under the R09 SSEED arc). Explore an
invisible/air keyboard from the ring's accel stream. The operator's reference repo:
**`github.com/lachlanmcalpine/colmi-ring`** -- authoritative for the approach he wants.

## REFERENCE REPO (the operator's pick) -- this supersedes my survey below
`lachlanmcalpine/colmi-ring` is a mature, well-executed **tap-based whole-word typing**
system (NOT tilt-cursor / air-writing / morse). How it works:
- **Input = finger taps.** A CNN does tap onset-detection + which-key classification from the
  raw accel stream; segmentation splits taps into words; a **whole-word DP-align decode against
  a 50k dictionary + a language model (SmolLM2-360M) re-rank** resolves ambiguity, so it
  "structurally cannot misspell." Reported **86% top-1 / 95% top-5** on coherent text.
- **It REQUIRES firmware patching for high-rate raw accel.** It byte-patches the firmware
  (**RTL8762E, ARMv6-M Cortex-M0 -- the SAME chip as our R09**) to stream raw motion at
  **~90 notif/s x 4 samples = ~352 Hz unfiltered** (measured via the accel NEW-data bit; the
  stock/filtered path is slower). Tap onset detection needs that temporal resolution.
- Python stack: `ring_reader.py` (BLE), `type_features.py`, `type_nn.py`/`type_ctc.py` (CNN/CTC),
  `type_decode*.py` (word decode + LM re-rank), `type_lm.py`, and **`firmware/build.py` = a
  reproducible RTL8762E patch builder** (directly analogous to our `r09_build_rawppg.py`).

## CORRECTION to my earlier read (and): the keyboard DOES need CFW
My first-pass "no CFW" was right for BASIC accel reading (stock `A10404 -> A103` via
`r09_raw_accel.py`), but WRONG for the keyboard: tap-typing needs the high-rate raw stream,
which needs a firmware patch (the reference does exactly this; Nosh also notes an accel-producer
speed tweak `7d 22 -> 02 22`). **So the air-keyboard rides the SAME CFW foundation as raw PPG.**
The CFW toolchain I built this session (`r09_build_rawppg.py` hook+stub builder,
`r09_dfu_flash.py`, `r09_emulate_stub.py`) is the machinery for it: add a high-rate raw-accel
emit (or bump the A103 producer rate) the same way we added the `a1 06` raw-PPG emit.

## Capability is already in hand (no CFW)
The stock ring streams raw 3-axis accel over BLE, no custom firmware:
`tools/r09_raw_accel.py` enables it (`a1 04 04` raw-on / `a1 02` raw-off on UART RX
6e400002) and decodes the `a1 03` notifications (signed 12-bit per axis, g = raw/2048*4).
So the input signal is a live gravity+motion vector from a single point on the finger.
Unknown until measured live: the A103 notification RATE (bounds gesture resolution; Nosh
notes a CFW tweak `7d 22 -> 02 22` that speeds the producer, so stock rate may be modest).

## Constraints of the form factor (drives the approach)
- **One 3-axis accelerometer, no gyro.** Static tilt (the gravity vector) is reliable;
  integrated motion/position drifts fast without a gyro. So orientation-based input is
  robust, free-air position/writing is noisy.
- **No on-device display.** The "keyboard" surface is a paired screen (phone/laptop, later
  AR), or audio feedback. The ring is the pointing/selecting device.
- **LIS3DH has hardware tap / double-tap** detection -- a reliable discrete "click".

## Candidate approaches (ring-appropriate)
1. **Tilt-to-select + tap-click (RECOMMENDED default).** Tilt the hand to move a cursor over
   a radial / T9 virtual keyboard on the paired screen; tap (LIS3DH) to select. Accel-only
   friendly (uses the gravity vector), deterministic, real throughput. Closest analogue: a
   D-pad / tilt game controller.
2. **Tilt-scroll + tap.** Tilt to scroll a character list, tap to pick. Simplest + most
   robust; usable with audio only (no screen); slower.
3. **Air-writing (unistroke).** Draw letters/strokes in the air, recognize with a $1/$P
   recognizer or small DTW/classifier on the accel trace. Highest ceiling but hardest
   accel-only (drift, per-user training, needs feedback). Likely what a "reference repo"
   would target -- hold for the operator's link before betting on it.
4. **Tap-code / morse.** Tap patterns -> chars. Very robust, no tilt; slow. Good fallback /
   accessibility mode.

## Recommendation (aligned to the reference)
Adopt the reference's tap-typing approach rather than my tilt-cursor survey (below). Reuse
`lachlanmcalpine/colmi-ring`'s pipeline where possible (its CNN + word-decode + LM are the hard,
already-solved part). Our contribution is the R09-specific CFW: a high-rate raw-accel emit built
on this session's `r09_build_rawppg.py`/`r09_dfu_flash.py` machinery (same chip, same hook+stub+
SHA-rebuild pattern). This bundles neatly with the raw-PPG flash: one CFW image could carry BOTH
a raw-PPG emit and a high-rate raw-accel emit.

## Gaps before building (reference link now RESOLVED)
1. ~~Reference repo link~~ -- DONE (: `lachlanmcalpine/colmi-ring`).
2. **Live accel data + the stock A103 rate** -- must measure whether stock A103 is fast enough
   for tap onset (the reference needed ~352 Hz via a patch; stock is likely slower). Needs the
   ring on a hand at a BT radio (the operator's laptop). This decides whether we need the CFW rate boost.
3. **CFW high-rate accel emit** -- if stock is too slow, add it via the raw-PPG CFW toolchain
   (analogous emit, or the Nosh `7d 22 -> 02 22` producer-speed tweak). Rides the same flash gate.

## Next
- Read the reference's `ring_reader.py` (BLE + accel format) + `firmware/build.py` (their RTL8762E
  patch) to map their approach onto our R09 offsets. Their patch is the template for the accel-rate
  emit; our `r09_build_rawppg.py` is the builder.
- Measure the stock A103 rate in a live session -> decide CFW-accel-rate yes/no.
- Then port the tap-decode pipeline (CNN + dictionary + LM) and tune on captured traces.

**Bonus find (2026-09-25, via the T-3973 vbat RE):** the stock R09 firmware ALREADY carries a
**BLE HID service** -- an HID **mouse/pointer report descriptor** (`05 01 09 02 a1 01 85 01 09 01
a1 00 ...` = Generic Desktop / Mouse / Report ID 1) sits at VMA `0x8448bc` in `r09.bin`, right
after a service callback pointer `-> FUN_00839f2e`. So the ring can present as an HID pointer
device over BLE without inventing the profile from scratch -- the air-mouse/air-keyboard CFW may
be able to reuse or re-point this existing HID descriptor + callback rather than adding a new GATT
service. Worth checking whether it is wired live or dormant when T-3975 is picked back up
(deprioritized by the operator, so parked; captured knowledge only).

---
_(survey below kept for reference; the tap-typing approach above is the chosen direction)_
