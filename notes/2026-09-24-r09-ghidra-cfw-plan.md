# R09 firmware RE (Ghidra) + CFW plan — raw PPG / body-temp / accel-keyboard

Date: 2026-09-24. Owner: Agent_b. Arc: Colmi R09 ring CFW (T-3973 raw PPG, T-3974 body-temp,
T-3975 accel air-keyboard). Trigger: The operator's goal — get raw PPG + body-temp direct off the ring.

## TL;DR (per goal)
- **Raw PPG (T-3973):** needs a **CFW producer patch**. Stock exposes only processed HR/SpO2 (the
  `0x69` real-time channel). Plan: locate the VC30F PPG sample input and emit raw samples over the
  existing `A1` BLE notification channel (model it on the `A103` raw-accel producer). Ghidra addresses
  below.
- **Body-temp (T-3974):** **NO CFW needed — stock BLE read (CORRECTED 2026-09-24).** The R09's body-temp
  sensor is its headline feature (temp-as-ANS-proxy is *why* it was chosen; R10/R11/R12 actually DROPPED
  it). Stock BLE exposes 0.1°C skin temp: **live** via cmd `115` / NotifyType.Temperature=5
  (`°C = uint16/100`, needs the enable-temp-measurement toggle + a worn ring) and **historical** via
  big-data types 0x22-0x2C, dataId `0x25`, 50-byte/day blocks (`°C = raw/10 + 20`, up to 8 days).
  Reference impls: `stansz/smart-ring` (`temp.py`), `dm94/colmi-ha`, Gadgetbridge (both subclass
  `colmi_r02_client`). My earlier "no temp string → HW dead-end" read was WRONG — the temp path is not
  named temp/therm (PPG-AFE or chip-internal). Build a thin reader on `colmi_r02_client`. Detail:
  `notes/2026-09-13-smart-rings-cfw-scope.md`.
- **Accel air-keyboard (T-3975):** **NO CFW needed.** Stock streams raw 3-axis accel over BLE via
  `A10404` (raw-on) → `A103` notifications (signed 12-bit X/Y/Z, g = raw/2048*4; raw-off `A102`). So
  this is a pure BLE-client project. Next: over-BLE confirm `A10404`→`A103` on our R09 (read-only).

## Chip / image / toolchain
- **SoC:** Realtek **RTL8762E**, ARM **Cortex-M0+**, BLE 5.2, Realtek Bee SDK (FreeRTOS). Flash XIP,
  dual-bank OTA. SRAM at 0x0020xxxx.
- **Image:** `scratch/RT09_3.10.21_251107.bin` (137,492 B; pulled from the app — plaintext, entropy
  ~6.9, NOT encrypted like the JieLi badges). Header: outer 0x50 + nested `T_IMG_HEADER_FORMAT` @0x50,
  Realtek payload SHA-256 @0x1c4-0x1e3 (the only integrity gate; already cracked — recipe in
  `2026-09-22-r09-sha-cracked-custom-image-recipe.md`). Version banner `RT09_3.10.21_251107` / `RT09_V3.1`.
- **Ghidra:** 12.1.4 on the GPU box (`~/tools/ghidra_12.1.4_PUBLIC`), JDK 21 tarball at `~/tools/jdk-21.0.12.1+1`
  (the jadx JRE is a JRE and Ghidra rejects it — a JDK is required). Image at `~/tools/r09.bin`.
  **Load base = `0x00824cac`**, ARM:LE:32:Cortex, BinaryLoader. Base derived empirically: the constant K
  where `ldr [pc]` literal values resolve to real strings (SysTick/MemManage/GPIO_Group/le_vendor_*
  cluster there). Report script `~/tools/r09_report.java` -> `~/tools/r09_ghidra_report.txt`.
- **capstone** venv at `~/.venvs/re`. **Nosh118/colmi-ring-tools** cloned at `~/ring-re/colmi-ring-tools`.

## Code-logic breakdown (symbols)
- Tasks: `app_main_task` ↔ `hub_task` (message passing: `app_send_msg_to_apptask`, `send_msg_to_hub_task`),
  plus `BLE_TASK DEV_TASK DRW_TASK GUI_TASK RTC_TASK touch_task pmu_task avi_play_task`.
- Biosignal: HR (`hr_module.c`) PPG-based on `m_heart_rate_timer_id`; **PPG algo = VC30F**
  (`spo2_VC30F_S_int_limit_ed01`); **HRV = `VC_HRV_16Bit_integration_6.0` RMSSD**; sport/steps
  (`app_ring_sport_data_id`).
- Motion: **LIS3DH** 3-axis accel over SPI (`lis3dh_spi.c`), `gsensor_read_timer_id` +
  `gsensor_shake_flag_timer_id` (shake/wake).
- BLE: Realtek Bee GATT server (`gatts_add_client`), `le_vendor_update_conn_param`, `m_ble_packet_timer_id`.
- OTA: dual-bank Bee, `m_ota_write_flag_id`.

## The `A1` command/notification protocol (from Nosh118, same RT0x/Realtek-3.x family)
- `A1` = UART-style command service for sensors + raw data (separate from the QRing DFU characteristic).
- `0x69` real-time channel kinds: 2=Blood pressure, 3=Blood oxygen, 4=Fatigue, 5=Health check,
  6=Realtime HR, 7=ECG, 8=Pressure, 9=Blood sugar, 10=HRV — all **device estimates (processed)**, not raw.
- Notification families: **`A103` = raw accelerometer** (12-bit XYZ); `A101/A102/A105` = other A1 traffic;
  **`A10404` = raw-on command**, `A102` = raw-off.
- DFU frames (QRing DFU write char): magic `0xbc`, cmd, LE payload len, CRC16/MODBUS (init 0xffff, poly
  0xa001) over payload. Cmds: 0x01 start, 0x02 init-metadata (9 B), 0x03 chunk.

## Nosh118 patch offsets — REFERENCE ONLY (RT02R 3.12; our RT09 3.10.21 differs, re-derive via Ghidra)
- `0x001e58` NOP A101 send; `0x001eb2` NOP A102 send; `0x001f74` NOP A105 send.
- `0x002248` A10404 raw-accel producer immediate (`7d 22`→`02 22` speeds it).
- `0x007c60`/`0x007cb6` notify queue retry/drop thresholds (`14 28`→`02 28`).
- `0x009480` NOP the Realtek conn-param update call (stops stream decay after the initial burst).
- **Do NOT patch `0x007ed4`** (timing-ish; harms later OTA recovery).

## Raw-PPG patch design (T-3973) — to finalise from the Ghidra map
1. Find the **VC30F PPG producer**: the function(s) that read raw PPG/AFE samples before VC30F/HR
   processing (Ghidra xrefs to `spo2_VC30F*` / `hr_module.c` / the HR timer callback).  [ADDR: TBD from report]
2. Find the **A103 raw-accel emit path** (the send function near file 0x2248 that pushes `A103`
   notifications) as the emit template.  [ADDR: TBD]
3. Patch: at the PPG sample point, call the same A1-notification send with the raw PPG value(s) under a
   new/free A1 subtype (e.g. `A106`), keeping the DFU/BLE services intact so re-flash stays possible.
4. Rebuild the image (fix the payload SHA-256 per the sha-cracked recipe; dual-bank so a bad image is
   inert). **Flashing is RESERVED — the operator present + explicit go.**

## Recovery / safety
- Dual-bank OTA: a bad image lands in the inactive bank, only activates on validation pass — old bank
  keeps running. SHA-256 is the only gate (cracked). RTL8762E ROM-bootloader wire recovery (LOG pin low
  at boot) is the hardware net; we also hold the stock image. **No flash without the operator present.**

## Next
- [ ] Slot in the Ghidra VC30F-producer + A103-emit addresses (report pending).
- [ ] Over-BLE test A10404→A103 on the R09 (T-3975, read-only, needs the ring in laptop BLE range).
- [ ] Verify R09 has/hasn't a temp sensor physically (T-3974).
- [ ] Build the raw-PPG patch image; hold for the operator's flash-go.

## Session status — 2026-09-24 overnight (Agent_b, unattended)
- **Base confirmed 0x00824cac** (e.g. `SysTick` @flash 0x00845478 is referenced by a literal word at file
  0xbb68). Re-confirmed 2026-09-24 AM: `hr_module.c` string @ file 0xdf74 => VMA 0x832c20 exactly, and the
  decomp resolves it as `s_..._00832c20` — so file_offset + 0x824cac = VMA holds across the whole image.
- **Ghidra project analyzed + saved on the GPU box at `~/tools/r09proj`** (Ghidra 12.1.4, JDK 21 at
  `~/tools/jdk-21.0.12.1+1`). Auto-analysis ran fully.

## Headless decompile — SOLVED 2026-09-24 AM (PyGhidra; the "interactive Ghidra" blocker is retired for the decompile/xref steps)
Both GhidraScript headless routes are walled on the GPU box: **`.java` postScript hangs in the OSGi bundle
compile** (the handoff's "android.media OSGi" snag), and **`.py` postScript errors "Ghidra was not started
with PyGhidra"**. Fix: run **PyGhidra as a standalone JPype process** (no GhidraScript machinery at all).
- Install (offline, from Ghidra's own bundled wheels — no internet, no compile): 
  `python3 -m pip install --no-index --find-links ~/tools/ghidra_12.1.4_PUBLIC/Ghidra/Features/PyGhidra/pypkg/dist --target ~/pyghidra_libs pyghidra`
  (the GPU box has no `python3.12-venv`, so `--target` + `PYTHONPATH` instead of a venv; gets pyghidra 3.1.0 + jpype1 1.5.2).
- Run (env: `GHIDRA_INSTALL_DIR=~/tools/ghidra_12.1.4_PUBLIC JAVA_HOME=~/tools/jdk-21.0.12.1+1 PYTHONPATH=~/pyghidra_libs`):
  `python3 tools/r09_ghidra_decompile.py`  (reuses the saved r09proj **read-only**, so base 0x824cac is preserved).
- **Output artifacts (committed to sseed-presence/scratch/):** `r09_decomp.c` = full C for **all 452
  functions** (all decompiled OK), `r09_funcs.txt` = name/entry/callers index. Grep these instead of
  re-running Ghidra. Xref-query helper: `tools/r09_ghidra_xref.py`.

## Producer-locating — refined root cause (2026-09-24 AM): base-register + offset string addressing, NOT rodata-SRAM-copy
The earlier "rodata copied to SRAM" hypothesis was wrong. The real reason flat scans AND Ghidra's own
default xref DB miss the biosignal producers: **string/global addresses are computed as
`literal-pool-base-pointer + offset`** (e.g. `*(DAT_00832c0c + 0x8c)`), so the exact string VMA
(0x832c20, 0x8464c4, …) is **never stored as a 32-bit word anywhere** in the image (verified: 0 occurrences
in file and in Ghidra memory), and `getReferencesTo` returns 0 for all of them except `hr_module.c` (which
Ghidra folded to a PARAM ref in `FUN_008329c2`). Consequence: the VC30F producer cannot be found by string
xref; it needs the string-base register tracked (interactive: label the base globals + re-analyze, or
follow the HR data struct through its base pointer).
- **Anchors found this pass:** debug-log fns `func_0x00004b66(0x23400000, <fmt>)` and
  `func_0x00004702(0x23000000, <fmt>)`; `FUN_008329c2` = an HR-module validator (logs `hr_module.c`);
  the HR data lives behind a global base pointer (`DAT_00832c0c`-style) accessed by field offset.
- **Biosignal string VMAs** (base+fileoff): `m_heart_rate_timer_id` 0x8294bc; `hr_module.c` 0x832c20;
  `lis3dh_spi.c` 0x831f60; `gsensor_read_timer_id` 0x831f24; `app_ring_sport_data_id` 0x828fac;
  `vc30fx_sc` 0x8452e0; `VC_HRV_..._addRMSSD` 0x8461a0; `spo2_VC30F_S_int_limit_ed01` 0x8464c4.

## Decompile findings 2026-09-24 PM — the A1 EMIT PATH is fully mapped (the patch's hard half)
From `scratch/r09_decomp.c`. These are the concrete hooks the raw-PPG patch needs:
- **`FUN_0082c8ac(&pkt16)` = the A1 TX-enqueue primitive.** memcpy's the 16-byte packet into a 127-entry
  ring buffer (ctx `DAT_0082ca88`: index @+4, entries stride 0x10 @ +6), bumps the index, then calls
  `FUN_0082c85a()` to flush/transmit. **This is the emit call the patch invokes.**
- **`FUN_00828b94(&buf, 0xf)` = the packet checksum** over the first 15 bytes (result is byte 15).
- **`FUN_00826aaa` = the record-builder template** (periodic A1 telemetry). For each record it: sets
  byte0=`0xa1`, byte1=subtype (emits `a1 01`, `a1 02`, `a1 03`, `a1 05` in sequence), fills the payload,
  checksums via `FUN_00828b94`, sends via `FUN_0082c8ac`. Copy this shape for a new `a1 <subtype>` record.
- **`a1 03` (accel) payload** comes from `FUN_00831870(&x,&y,&z,1)` = reads the latest XYZ from the
  **accel/motion context `DAT_00831aa8`** (samples at +0x3c/+0x3e/+0x40, orientation-remapped by
  `*DAT_00831aa8` = 'D'/'#'/'('). `FUN_0083199e` is the accel/motion sample handler on the same ctx.
- **8 A1 producers** = callers of `FUN_0082c8ac`: `FUN_00826aaa`, `FUN_0082a690/a6a8/a6fa/a840`,
  `FUN_0082b116/b288/b360` (the `0x69` realtime-channel handlers are among these).
- **Messaging layer:** `FUN_00832870` / `FUN_008328fe` = app_send_msg_to_apptask (queue ctx
  `DAT_00832c0c`); sensor events flow as messages. (NOT the health store — earlier mis-read.)
- **Architecture:** sensor -> per-sensor context ring buffer -> reader fn -> A1 record -> `FUN_0082c8ac`.
  Accel/motion ctx = `DAT_00831aa8`. **PPG/HR ctx = a SEPARATE global, not yet pinned** (the one remaining unknown).

## Next (raw-PPG T-3973) — only the PPG SOURCE remains, then build + reserved flash
- [ ] **Pin the PPG sample buffer** (the raw pre-VC30F optical samples): its context global (the analog of
  `DAT_00831aa8`) and the VC30F caller. ⚠ **Go INTERACTIVE — do NOT re-try automated string-xref.** Three
  automated approaches were tried 2026-09-24 and ALL returned 0 for the VC30F/spo2/HRV/hr strings: (1) raw
  little-endian VMA byte-scan of the image; (2) Ghidra `getReferencesTo`; (3) `SymbolicPropogator` +
  `ConstantPropagationContextEvaluator` per function — first attempt `r09_resolve_refs.py` was buggy
  (read-only, no transaction, manual getRegisterValue-walk), so it was redone CORRECTLY in
  `r09_resolve_refs2.py` (WRITABLE project copy + transaction + makeReference + re-query getReferencesTo).
  The corrected run DID create a new ref (app_ring_sport_data_id, proving the method works) but STILL
  returned 0 for vc30f/spo2/hrv/m_heart_rate_timer_id/lis3dh/gsensor. So per-function constant propagation
  genuinely cannot reach these — the base pointer is established cross-function or loaded from memory, beyond
  single-function flow. This is a SOUND negative result, not a tooling slip. Root cause: base-register+offset
  addressing with a cross-function/memory-loaded base.
  In interactive Ghidra the decompiler + manually labeling the string-base globals resolves these naturally.
  Litpool-proximity VC candidates (noisy — the 0x83f-region hits are config/OTA, verified via FUN_0083efcc =
  malloc+memcpy): `FUN_0083dc34` (4488 B, near VC_HRV), `FUN_0083f814` (10120 B). Also find the HR-timer
  callback via the `m_heart_rate_timer_id` create-site (also base+offset -> interactive).
- [ ] **Build the patch:** add an `a1 <free-subtype>` record that copies raw PPG samples from that buffer and
  calls `FUN_0082c8ac` (model on the `a1 03` block in `FUN_00826aaa`); keep it under a raw-on gate like the
  accel A10404. Fix payload SHA-256 (sha-cracked recipe). **Flash RESERVED (the operator present).**

## INTERACTIVE GHIDRA SESSION GUIDE (2026-09-24, the operator said "you drive"; scripted analysis exhausted)
For a human at the Ghidra GUI (or an Xvfb+xdotool drive on the lab VM, which has sudo — the GPU box lacks Xvfb/sudo).
Project `~/tools/r09proj` on the GPU box, base 0x00824cac. Goal: find where raw pre-VC30F PPG samples are read,
then emit them via the (already-mapped) A1 send.

**TARGET = the emit path (done, ready to hook):**
- `FUN_0082c8ac(&pkt16)` = A1 TX enqueue (memcpy 16B to ring @ DAT_0082ca88, then FUN_0082c85a flush).
- `FUN_00828b94(&buf, 0xf)` = 15-byte checksum.
- `FUN_00826aaa` = record-builder template; its `a1 03` block calls `FUN_00831870(&x,&y,&z,1)` which reads
  the accel/motion ring buffer at ctx `DAT_00831aa8` (samples @ +0x3c/+0x3e/+0x40). **The PPG path has an
  analogous sample buffer + a reader — that reader is the producer we need.**

**Why scripting stalled (what the GUI human must do that scripts can't):** the fw loads string/global bases
via a register set cross-function or from memory, so Ghidra auto-analysis + SymbolicPropogator + the
decompiler all leave the VC30F/HR string refs unresolved (proven: 3 methods, all 0). In the GUI: go to a
biosignal string, and where "References" is empty, SEED the base — set the assumed register value (or label
the .data global that holds it) at the loading function, then re-decompile; the offsets then resolve and the
VC30F/hr_module functions become identifiable.

**String addresses to navigate to (base+file_off):** spo2_VC30F 0x8464c4, VC_HRV_..RMSSD 0x8461a0,
vc30fx_sc 0x8452e0, m_heart_rate_timer_id 0x8294bc, hr_module.c 0x832c20, lis3dh_spi.c 0x831f60,
gsensor_read_timer_id 0x831f24.

**Two fast entry points:**
1. **HR timer callback:** find `os_timer_create` (Realtek Bee) call that passes the `m_heart_rate_timer_id`
   name (0x8294bc) — its callback arg is the HR handler; decompile it -> the PPG AFE read + VC30F call + the
   raw-sample buffer.
2. **PPG-buffer-by-analogy:** find who FILLS the accel ctx `DAT_00831aa8` (the accel sample ISR/handler),
   then find the sibling PPG sensor handler; its target buffer is the raw-PPG store.

**Ruled out (don't chase):** `FUN_0083dc34` = float helper; `FUN_0083f814` (10KB) + `FUN_00834488` =
soft-float calibration (dmul/dadd on coefficients), NOT VC30F — the 0x845-846 rodata mixes strings with
float constants, so litpool-proximity to it is noise. `FUN_0083efcc`/`FUN_0083f24c` = config/OTA (malloc).

Once the producer + raw buffer are found: build the `a1 <free-subtype>` emit (per the template above),
SHA-fix, flash (the operator present).

### Structural map from the live session (2026-09-24 PM, deeper — Ghidra RESOLVES the SRAM structs)
Key insight: Ghidra resolves the ring's SRAM data/context structs (unlike the flash string bases), so the
sensor pipelines are traceable by SRAM references, EXCEPT the dynamic HR/PPG values which are written through
passed struct pointers (str val,[rX+off] where rX is a runtime sub-struct ptr) — those need manual
decompilation reading to trace to the producer.
- **ACCEL pipeline (the template):** handler `FUN_0083199e` does `ldr r7,[0x831aa8]` -> ctx @ **SRAM
  0x20bd94** (sample ring at +0x30; per-entry X/Y/Z at +0xc/+0xe/+0x10), orientation byte at ctx[0]
  ('D'/'#'/'('), then `bl FUN_00842470` = the accel **processor**. Emit-reader for a1 03 = `FUN_00831870`
  (same ctx).
- **HEALTH struct @ SRAM 0x20c00c** (flash ptr at 0x832c0c). Value accessors (feed the a1 records):
  `FUN_00832b66` -> ctx+0x60 then +0x2c = 0x20c098; `FUN_00832b6e` -> +0x28 then +0x2c = 0x20c060;
  `FUN_00832bdc` -> +0x6 = 0x20c012. Only READs auto-resolve; the WRITERS use pointer arithmetic (wall).
- **`FUN_008329c2`** = HR validator; it resolved hr_module.c only because it uses a SHORT-RANGE `adr`
  (string 0x832c20 is ~0x248 bytes away). Far strings (spo2_VC30F 0x8464c4 etc.) use a different (unresolved)
  base load — that's why they never xref.
- **SRAM sensor/subsystem contexts** (flash ptr -> SRAM, referenced by function clusters): 0x20b79c (big
  0x82d21c-0x82db52 cluster), 0x20bbf0 (0x82df08-0x82e164), 0x20bc48 (0x82f30x), 0x20bd28, 0x20bd30
  (0x8301b0-0x830476), 0x20bd7c (0x82fde2-0x8300ae), 0x20bd94 (accel). **The PPG/HR sensor ctx is one of the
  0x20bd-range structs; its handler is the twin of FUN_0083199e (reads its ctx + calls a big processor = VC30F).**
- **Next (manual, in the GUI):** read FUN_00842470 (accel processor) as the template, then find the handler
  reading a different 0x20bd ctx that calls a big processor -> that processor is VC30F, its input buffer is
  the raw PPG. Then emit that buffer via FUN_0082c8ac. Scripts used: r09_ghidra_decompile.py, hr_trace.py,
  sram_ctx.py, disasm_fn.py (on the GPU box ~/tools/).

## RESOLVED 2026-09-24 PM (session-2, Agent_b + the operator live) — raw-PPG pipeline fully pinned
The PPG SOURCE is found. Verified by decomp trace (`r09_decomp.c`) + the SRAM ctx map (`sram_ctx.py`) + the
health-field xref (`hr_trace.py`), cross-checked by the sensor-read caller fan-out. The biosensor driver is
the **0x834xxx-0x836xxx cluster** (NOT 0x832xxx, NOT 0x842xxx/accel). Pipeline, top to bottom:
- **`FUN_00833de0` = the HR sampling tick / timer callback** (empty callers => pointer-invoked). Allocates 4
  stack locals (HR out, quality out, rawA, rawB), calls the frame `FUN_00835bd6(DAT_00834134, &hr, &qual,
  &rawA, &rawB)`, then `FUN_00833c56`.
- **`FUN_00835bd6` = the PPG processing frame.** Sequence: `FUN_008351c8` (init/select) -> t0=`FUN_008339b2`
  -> **`FUN_008362aa(sensor, &rawA, &rawB)` (RAW READ)** -> t1=`FUN_008339b2` -> stores raw into ring
  `DAT_00835f24` (+0x60 chA, +0x88 chB; also sensor state @ +0x10/+0x38; index `*(DAT_00835f24-0x14)`) ->
  **`FUN_00835ad0(rawA, rawB, t0, t1, t0, ...)` = VC30F estimator** -> writes HR/quality back via the out-ptrs.
- **`FUN_008362aa` = THE RAW PPG READ.** `(int sensor, short *outA, short *outB)`: mode byte @sensor+1 (0x10 or
  0x30) selects sub-cmd 5 or 6, `FUN_00833942(cmd, &buf, 4)` reads 4 bytes, unpacks big-endian:
  `*outA = buf[0]<<8 | buf[1]`, `*outB = buf[2]<<8 | buf[3]`. **These two 16-bit values are the raw pre-VC30F
  optical channels (red/IR).**
- **`FUN_00835ad0` = VC30F estimator core.** ctx `DAT_00835b10`/`DAT_00835b00`/`DAT_00835f24`; does RR-interval
  timing math (deltas gated <0x14, <0x20) -> HR. This is the processor to bypass for raw.
- **`FUN_00833942` = the low-level sensor read primitive** (msg cmd `0x33` via `FUN_008328fe`, under a bus
  mutex `func_0x000120f0`/`func_0x00012118`). **12 callers, all 0x834-0x836** => that IS the biosensor driver
  cluster (FUN_00834c92, 008360d8, 0083620a, 00836230, 008362aa, 00836300, 0083683c, 0083686e, 0083698e,
  00836a22, 00836ab2, 00836b56 — each reads a different sensor register: HR/SpO2/PPG/temp/etc.).

### Raw-PPG patch design (ready to build; flash still RESERVED)
- **Hook site:** in `FUN_00835bd6`, immediately after the `FUN_008362aa` call returns (raw in rawA/rawB), OR in
  `FUN_00833de0` after `FUN_00835bd6` returns (raw in its local rawA/rawB). Prefer FUN_00835bd6 (closest to the
  source, before any VC30F mutation).
- **Emit:** build a 16-byte `a1 <free-subtype>` packet (byte0=0xa1, byte1=subtype e.g. 0x06, payload = the two
  16-bit raw values + optional index/timestamp), checksum `FUN_00828b94(&buf,0xf)`, send `FUN_0082c8ac(&pkt16)`.
  Model byte-for-byte on the `a1 03` accel block in `FUN_00826aaa`.
- **Gate:** behind a raw-on flag mirroring the accel A10404 raw-on, so stock behaviour is unchanged until enabled.
- **Then:** payload SHA-256 fix (sha-cracked recipe), dual-bank flash. **Flash RESERVED — needs the operator present +
  explicit go (he is present this session).**

### PATCH BUILT + offline-verified 2026-09-24 PM (the operator "go for it") — NOT YET FLASHED
Builder: `tools/r09_build_rawppg.py` (keystone-thumb asm + capstone verify + the cracked-SHA rebuild). Runs on
the GPU box with `PYTHONPATH=~/kslib` (keystone-engine + capstone installed there via `pip --target ~/kslib`). Output
`scratch/r09_rawppg.bin` (gitignored; regenerate with `python3 r09_build_rawppg.py r09.bin r09_rawppg.bin`).
- **Hook:** VMA 0x835c06 (file 0x10f5a), the `bl 0x8339b2` right after the raw read `FUN_008362aa`, replaced by
  `bl 0x8465c0` (bytes `10 f0 db fc`). Context intact: `...bl 0x8362aa / bl 0x8465c0 / mov r3,r0...`.
- **Stub:** appended at EOF, VMA **0x8465c0**, 58 bytes. Builds a 16B `a1 06` packet (byte0=0xa1, byte1=0x06,
  [2:4]=rawA=`*r7`, [4:6]=rawB=`*[sp+0x4c]` = the displaced param_5 slot, rest 0, byte15=`FUN_00828b94` 8-bit sum),
  sends via `FUN_0082c8ac`, then runs the displaced `bl 0x8339b2` and `pop {r4-r7,pc}` back to 0x835c0a with the
  timestamp in r0 — so VC30F still gets its t1 and HR is unaffected. r4-r7 preserved across all calls (AAPCS).
- **Rebuild (cracked-SHA recipe):** payload_len @0x58 = filesize-0x450 (0x214fe); not_ready @0x52 bit7 cleared
  (0x81->0x01); new payload SHA @0x1c4 = `4a03cfa955b0f1d3c0e164268d9b32d4746c494c6052be765f472b0c8126a0ab`;
  body-sum @0x0c = 0x00c18158. New size 137550 (+58 B). whole-file sha256 = `d30dbd44...483dabfc`.
- **Verification:** stock SHA reproduced byte-exact BEFORE patch (seg math validated on this build); after patch,
  independent reopen confirms SHA/body-sum/payload_len all self-consistent; capstone disasm of hook + stub matches
  the design instruction-for-instruction.
- **KNOWN LIMITATIONS (address before flash):** (1) emits every PPG frame with NO raw-on gate — production needs an
  A104-style enable flag so stock behaviour is unchanged until toggled (BLE congestion / battery otherwise).
  (2) built on stock **3.10.21** (ring runs 3.10.22, one patch ahead) — near-baseline, not exact.
- **FLASH GATE (updated 2026-09-24 PM, the operator):** The operator is buying a SECOND R09 to flash (keeps his daily
  ring stock as the known-good backup). So the flash target is a sacrificial unit, and a first BLE-DFU attempt needs
  no recovery wires (worst case = lose one cheap ring, not the data ring). Residual risk flagged to him: if our
  (untested) patch soft-bricks it in a way BLE-DFU cannot recover, that unit is gone. Dual-bank + verified SHA make a
  hard-brick unlikely (a rejected image just does not activate). Flash still RESERVED: The operator present + explicit go,
  once the ring arrives.
- **BLE-DFU FLASHER BUILT + verified 2026-09-24 PM:** `tools/r09_dfu_flash.py`, grounded in the Nosh118 DFU RE
  (2026-09-22-r09-dfu-ota-nosh118-deepdive.md). Offline core VERIFIED: CRC16-MODBUS (canonical 0x4b37), frame
  builder (0xBC+cmd+len+crc+payload), Init metadata, 1024-byte chunker, 240-byte BLE slicing. Dry-run on
  r09_rawppg.bin: init(0x02) payload = `044e190200e2033a8e` (type 0x04, len 137550, crc 0x03e2, bytesum 0x8e3a),
  135 chunks / 139 frames / ~676 writes; Data#1 opens with the wrapper magic e5c3bd81 (correct). SAFETY: --dry-run is
  the default; transmit needs --flash --confirm (mechanism-enforced reservation). TO CONFIRM on first live handshake:
  the Start(0x01) payload (implemented empty) and the exact reply/status framing; and whether R09 honours initType 0x04.

### Hook safety verification -- "does the patch break BLE?" (2026-09-24 PM, the operator)
Methods applied, all OFFLINE / no hardware:
1. **Register/stack (static):** the stub is AAPCS-clean -- push/pop preserves r4-r7, it returns to 0x835c0a with
   r0 = the displaced timestamp result, and r3 (clobbered by the restore path) is dead at 0x835c0a (`mov r3,r0`
   overwrites it). No caller state corrupted.
2. **The send SELF-GATES on BLE state:** FUN_0082c8ac calls FUN_0082bc66 first, which returns 1 ONLY if
   `*(DAT_0082bd28+0x11) == 0x02` (BLE-connected). So our emit is a NO-OP when disconnected -- it never touches the
   127-entry TX ring or the flush at the wrong time. The disconnected-break risk is nil BY CONSTRUCTION.
3. **Emulation proof (Unicorn, `tools/r09_emulate_stub.py`):** executed the stub against the REAL firmware bytes
   with a mock context. VERIFIED: emits exactly ONE `a1 06` packet = a1 06 + rawA(LE) + rawB(LE) + 9x00 +
   firmware-computed checksum (`a106cdab341200000000000000000065` for rawA=0xABCD/rawB=0x1234, checksum by the
   firmware's own FUN_00828b94); r4-r7 preserved; the displaced FUN_008339b2 runs and its result reaches r0;
   returns to 0x835c0a. Since the ONLY change to FUN_00835bd6 is `bl 0x8339b2 -> bl stub` and the stub replicates
   that call's effect plus the additive emit, the HR/VC30F path is provably unaffected.
- **Proven offline:** no CPU-state corruption; emit is correct + connection-gated.
- **Still needs the live smoke test (sacrificial ring):** timing/stack-depth under load, and BLE congestion during
  wear (the emit fires every PPG frame while connected).
- **RAW-ON GATE (deferred, empirical-first):** a gate (emit only when explicitly enabled) would make the ring
  byte-identical to stock until opt-in. Rather than build it blind (guessing a flag + control-command mechanism)
  before we know the real PPG frame rate, measure congestion on the sacrificial ring first (the guard already covers
  the disconnected case); add the gate if it congests, or before any daily-ring use. Cheap to add once measured.
