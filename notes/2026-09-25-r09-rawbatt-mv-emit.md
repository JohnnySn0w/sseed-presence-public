# R09 raw battery-mV emit — CFW design + RE progress (T-3973 rider)

Continues the 2026-09-24 CFW session (see `2026-09-24-r09-cfw-session-decisions.md`).
Authorized by the operator ("Build it in!") as a rider on the raw-PPG CFW: expose
the raw battery **voltage (mV)** instead of / alongside the derived percentage, so the
drain curve has real resolution (the stock % is a coarse voltage proxy, ~150-180 uAh per
1% step, no coulomb counter). **Build + offline-verify only. Flash stays RESERVED**
(needs the 2nd R09 + the operator present + go).

## Chip correction (important)
The R09 ring is a **Realtek RTL8762E** (Cortex-M0, plaintext ARM Thumb, load base
`0x824cac`). NOT JieLi — the JieLi part is the **badge (E92)**. I mis-stated "JieLi power
core" to the operator on; the conclusion (raw mV exists internally, needs a firmware
emit, rides the planned flash) is unchanged, but the vbat source is a Realtek ADC path
(via ROM thunks `func_0x0000xxxx`), not a JieLi PMU.

## Confirmed
- **Stock CMD_BATTERY `0x03` reply = `[0x03, level%, charging, ..., cksum@0xf]`, percentage
  only.** No mV field. (From `tools/r09_ppg_capture.py` `parse_battery` + the live drain log:
  `battery=100%`.) So raw mV genuinely requires a firmware-side emit; it is not hiding in a
  stock frame.
- **Emit infrastructure is PROVEN + Unicorn-verified** (reused from the raw-PPG stub,
  `tools/r09_build_rawppg.py`):
  - 16-byte notify enqueue: `FUN_0082c8ac(&pkt16)` — gates on `FUN_0082bc66()` (BLE-connected),
    memcpy's the 16 bytes into the TX ring at `DAT_0082ca88+6 + idx*0x10`, `idx = (idx+1) mod 0x7f`,
    then `FUN_0082c85a()` kicks the TX. This is the single low-level notify path for ALL vendor
    packets.
  - Checksum: `FUN_00828b94(buf, 0xf)` -> byte at `[0xf]`.
  - A1 realtime family: `FUN_00826aaa` builds `byte0=0xa1` bursts (subtypes 1..5 in use; my
    raw-PPG stub added subtype `0x06` via the hook `bl <stub>` @`0x835c06` inside `FUN_00835bd6`,
    right after the raw PPG read `FUN_008362aa`).
  - Other opcode senders (direct callers of `FUN_0082c8ac`): `0x73` big-data (`FUN_0082b116`;
    sub-ids `0x12`, `0xc`, `0x25`=temp, ...), `0x02` (`FUN_0082b360`), `0x69` (`FUN_0082b288`),
    `0x39`/`0x1e` (`FUN_0082a6fa`), `0x7a`/`0x3c` (`FUN_0082a840`). The generic
    `FUN_0082a690(opcode, payload)` is dead / table-only (no code callers).

## OPEN — the one remaining RE item: the vbat source
None of the direct `FUN_0082c8ac` callers builds a constant `byte0=3`, so the CMD_BATTERY
handler almost certainly **echoes the RX command buffer** (byte0=3 comes from the request)
and fills `level`/`charging` before sending. Not yet pinned by flat grep of `r09_decomp.c`
— the dispatch is a function-pointer table + ROM thunks, which the flat DumpDecomp output
hides. Needs an interactive Ghidra pass:
1. Find the **RX write-characteristic callback** (true command dispatcher): the function that
   verifies an incoming 16-byte command's checksum (`FUN_00828b94` on the RX side) and
   branches on `byte0`. Trace `byte0 == 3` -> battery handler.
2. In that handler, find where `level` (and `charging`) are read — expect a **battery-level
   global** updated by a periodic ADC sampler. That global (or the sampler) is where vbat
   lives.
3. Determine whether a **pre-conversion mV** value is stored (Realtek battery-measure usually
   samples ADC -> mV -> maps to %). If a mV global exists, that is the emit source; if only a
   raw ADC count is kept, emit the count + document the ADC->mV scale.

### RE finding (2026-09-25): no dispatch table — direct-call chains
Confirmed by three methods (call-graph grep; a Thumb-pointer-run scan; a full-image
pointer-to-known-entry scan of `r09.bin`): the whole image has only **2** words that point
to a known function entry, i.e. **there is no function-pointer dispatch table**. Command
routing is if/else **direct `bl` chains** through the `0x8342xx`–`0x8345xx` and `0x835exx`
layers. So the battery handler must be reached by tracing the **RX write-characteristic
callback** (registered with the ROM BLE stack — its pointer is one of the few data-stored
code pointers) down the direct-call chain to the `byte0==3` branch. That is an interactive
Ghidra trace, not a batch scan — do it in a focused session (the batch avenues are now
exhausted and documented here so they are not repeated). Toolchain note: `analyzeHeadless`
Jython `-postScript` threw before writing under this project config; the pure-python
`r09.bin` scans (in `~/tools/find_table.py`, `~/tools/probe_ptrs.py`) are the reliable offline avenue.

**Correction — earlier "only 2 code-pointers" was an artifact of matching KNOWN entries only.**
Registered callbacks are functions Ghidra never named (no xref), so their literal-pool pointers
were skipped. Re-scanning for Thumb code-pointers to ANY `.text` address (`~/tools/probe_callbacks.py`)
found **176** candidates and **20 clusters** — the GATT service/callback tables.

**BREAKTHROUGH (2026-09-25 part 2): located the GATT service callback table** (~`0x843cxx`–`0x844xxx`).
Each service struct = header `00 00 00 00 | 00 00 02 00 | 00 00 00 00 | 11 00 00 00` + a
`{read_cb, write_cb, cccd_cb}` Thumb-pointer triple (Realtek `T_FUN_GATT_SERVICE_CBS`). Found:
- `0x843cd4` -> {`0x82d70c`, `0x82d736`, `0x82d78c`}
- `0x843d98` -> {`0x82d824`, `0x82d84e`, `0x82d8a2`}
- `0x843ea0` -> {`0x82d976`, `0x82da20`, `0x82da8e`}
- `0x8448bc` -> HID service (`FUN_00839f2e` + the HID mouse report descriptor; see T-3975 note).

Disassembled the write callbacks: **these three are CONFIG/TLV services, NOT the Colmi command
protocol.** `write_cb 0x82d84e` dispatches on *attrib_index* (1–4), each branch a TLV
serialize/parse via helpers `0x82d72e`/`0x82d742` (reads bitfield config, appends type-1/2/3
fields). No wide opcode dispatch, no battery.

**So the Colmi vendor-UART command service (battery `0x03`, realtime-HR `0x1e`, big-data `0x73`)
is a different service, still unpinned but now well-localized.** Its TX side IS known: 16-byte
enqueue `FUN_0082c8ac` (gates on connect `FUN_0082bc66`), built by `FUN_00826aaa`(0xa1 realtime),
`FUN_0082b116`(0x73 big-data), `FUN_0082a6fa`(0x39), `FUN_0082a840`(0x7a). The RX write callback /
opcode dispatcher is the remaining unknown. **Strongest lead: the 9-pointer table at `0x843ac0`**
-> {`0x8286e8`,`0x828808`,`0x828820`,`0x828836`,`0x82883c`,`0x828c3e`,`0x828cae`,`0x828cc4`,`0x828cda`}
(an unnamed handler table my known-entries scan missed); plus clusters at `0x8254a8`,`0x8256c4`,`0x8289a0`.

**Finish in Ghidra (not hand-disasm):** open `r09proj`, define the UNNAMED functions at the
addresses above, decompile them, find the write_cb that reads `value[0]` as a wide Colmi opcode
(cmp to `0x1e`/`0x73`/`0x03`), follow the `==3` branch to the vbat/battery-level global, then emit
that global via the proven a1-stub. Scan scripts saved in `~/tools/`: `find_table.py`,
`probe_ptrs.py`, `probe_callbacks.py`, `disasm_writecb.py`.

**UPDATE — `0x843ac0` lead ELIMINATED (batch avenue now definitively closed).** Disassembled all
9 handlers of that table (`0x8286e8`,`0x828808`,`0x828820`,`0x828836`,`0x82883c`,`0x828c3e`,
`0x828cae`,`0x828cc4`,`0x828cda`): they are **state-machine / queue / packet-builder helpers**
(`cmp r7,#1/2/3` mode dispatch, struct-field manipulation at `[r4]`, checksum via `0x828b94`),
**none reads `value[0]` against the wide Colmi opcode set** — so this is NOT the command
dispatcher. With the GATT service structs (config/TLV + HID) and this table all checked, every
callback structure the batch scans surfaced is eliminated. The vendor-UART command dispatcher
addresses its state via a base-pointer-relative load that **only the Ghidra decompiler resolves**
(same root cause as the earlier T-3973 producer-hunt: base-reg+offset addressing defeats flat
scan / capstone / SymbolicPropagator — see the T-3973 transition log). **Batch is exhausted;
finishing the vbat source requires the interactive Ghidra session, full stop.**

## VBAT SOURCE FOUND (2026-09-25) — RE CRACKED, hook FUN_00827674 entry (supersedes the above)
The dispatcher hunt was the wrong target. Direct hit: **`FUN_00827674` @`0x827674` = the battery
voltage->% conversion** (piecewise-linear over a 12-point descending breakpoint table loaded via
`ldr r1,[pc,#0x18c]` -> ptr at `DAT_0082780c`/`0x82780c` -> table @`0x844dec`; interpolate + clamp
0-100; returns the %). Its input **`param_1` (r0) = the raw pre-% battery voltage** — exactly the
value we want. Entry:
```
827674 push {r4,r5,lr}
827676 sub  sp,#0x1c
827678 mov  r5,r0          ; r5 = vbat (saved; r0 untouched by push/sub)
82767a movs r2,#0x18
82767c ldr  r1,[pc,#0x18c] ; pc-relative -> table ptr; DO NOT displace
```
Like the opcode handlers, FUN_00827674 has NO resolved callers (indirect-dispatched) — but that
no longer matters: we hook its ENTRY, not its caller, sidestepping the whole broken call graph.

**Emit design (a1-07):** displace `mov r5,r0`(0x827678)+`movs r2,#0x18`(0x82767a) [4B, both
position-independent; NOT the pc-relative ldr] with `bl <stub>`. Stub mirrors the proven
r09_build_rawppg a1-06 stub: save vbat, build 16B `[0xA1,0x07,vbat_lo,vbat_hi,...]`, cksum
`FUN_00828b94(&pkt,0xf)`->`[0xf]`, send `FUN_0082c8ac(&pkt)` (self-gates on BLE-connect via
`FUN_0082bc66`), then redo `mov r5,r0`+`movs r2,#0x18` and return to `0x82767c` (ldr keeps its
pc-relative offset). AAPCS-clean + Unicorn-verify before flash.

**Unit:** the 0x844dec table bytes did not parse as clean voltages (transform or a wrong parse),
so confirm mV-vs-ADC-counts EMPIRICALLY post-flash (raw range ~3000-4200 => mV; ~2000-4095 => ADC).
Either way it is far finer than the 1% steps.

**Build:** extend `r09_build_rawppg.py` with this second hook+stub. The operator's plan:
flash PPG-only first; if stable, flash a combined PPG+battery patch (= PPG hook + this vbat hook).
Gated on the 2nd R09. This RETIRES the "needs interactive Ghidra" blocker for the vbat source.

## PATCH BUILT + UNICORN-VERIFIED (2026-09-25) — battery CFW is software-complete
`tools/r09_build_battery.py` builds `r09_battery.bin` from stock `r09.bin`: validates the stock
SHA, asserts the displaced bytes @0x827678 are exactly `05461822` (mov r5,r0 + movs r2,#0x18),
assembles the 54B a1-07 stub @0x8465c0, writes `bl 0x8465c0` @0x827678, regenerates integrity
(payload_len@0x58, not_ready@0x52, SHA@0x1c4, body-sum@0x0c). `tools/r09_emulate_battery.py`
Unicorn proof PASSES: exactly one `a1 07` emit (`a107<vbat-LE>00..00<cksum>`, checksum by the
REAL FUN_00828b94), r5=vbat + r2=0x18 (displaced-insn effects preserved), r4/r6/r7 preserved
(AAPCS), returns to 0x82767c. So the %-computation continues identically and we get raw vbat over
BLE whenever the FW samples battery + a central is connected.
**Combined PPG+battery patch = apply BOTH hooks (0x835c06 PPG + 0x827678 battery) + append both
stubs, regen integrity once.** Build+verify that right before the battery flash (the operator's plan:
PPG-only flash first on the 2nd R09; combined only after PPG stability). Flash RESERVED.

## Two candidate designs (both reuse the proven emit infra)
- **Design A (preferred, general):** new A1 subtype `0x07` carrying vbat mV (2 bytes LE), via a
  small stub calling `FUN_0082c8ac`. Hook a periodic context where vbat is fresh (the battery
  sampler tick) or piggyback right after the battery handler reads `level`. Capture tool decodes
  `a1 07`.
- **Design B (cleanest for the drain test):** append mV to the CMD_BATTERY `0x03` reply's unused
  bytes `[3..4]` by hooking the battery handler. Keeps it on the command the drain tool already
  polls — no new subscription, apples-to-apples with the baseline. Preferred IF the handler is a
  clean single hook site.

## Gate
Must be Unicorn-verified (AAPCS-clean, self-gates on BLE-connected) before it rides the reserved
2nd-R09 flash. **No deadline** — the flash is gated on the incoming 2nd R09, which has not
arrived. Finish the vbat RE in a focused Ghidra session before then.

## Stock drain baseline (2026-09-24 run) — NULL result, motivates raw-mV
`r09_ppg_capture.py --trigger-hr --seconds 7200 --sample-interval 300` on the operator's laptop
(addr `00:00:5E:00:53:02`, log `r09_drain_20260924_185755.log`). First attempt failed to
connect (ring had bonded to his phone off-finger); after he cleared it the run connected and
held a **stable link for 115 min, 24 samples**. Result: **battery = 100% the entire run,
0%/hr** (0 raw a1-06 packets, confirming stock FW). The tool flagged it: `drop<=1, run longer`.
**This is the % resolution floor, NOT real zero draw.** From a full charge the voltage-derived
% sits on the flat top of the Li-poly curve, so genuine idle draw (BLE-connected + periodic HR)
stays under the 1%/~150-180uAh step for hours. A stock baseline therefore needs either a
multi-hour run from full, or a start mid-charge, or — the right instrument — **raw mV via the
CFW** (this note). Surfaced to the operator with those 3 options; lean = wait for the
raw-mV CFW on the 2nd R09.

## Combined PPG + battery image — BUILT + emulator-verified (2026-09-25, later)
Pre-built so flash day needs no assembly. `tools/r09_build_combined.py r09.bin r09_combined.bin`
applies both hooks in one pass and regenerates integrity once. The PPG stub sits at the stock EOF
(0x8465c0, the same VMA as r09_rawppg.bin, so the PPG half is identical to the flash-#1 image) and
the battery stub follows at 0x8465fc (2 B pad for alignment). Result: 137606 B, SHA @0x1c4
`39c84101...3a42e6`, file sha256 `5922fede...2d5433`; lives at the GPU box `~/tools/r09_combined.bin`.

Verification: (1) both single-hook builders were refactored to expose `stub_asm()`, and their
rebuilt outputs are byte-identical to the previously verified r09_rawppg.bin / r09_battery.bin;
(2) both emulators gained a `hook` entry mode that starts at the patched `bl` itself rather than at
a hard-coded stub VMA, and both PASS on the combined image (one a1 06 / a1 07 emit with the
firmware's own checksum, displaced effects intact, AAPCS-safe, correct return); (3) inside the
stock region the only changed bytes are the two 4-byte hook sites plus the integrity fields.
Sequencing is unchanged: PPG-only flash first, combined image only after it proves stable.
