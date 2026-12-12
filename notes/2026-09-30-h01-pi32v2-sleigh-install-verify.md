# H01 pi32v2 Ghidra SLEIGH: install + instruction-level disasm verified (T-4414)

**Mapping follow-up (2026-10-02):** [stock power scope](2026-10-02-h01-stock-power-scope.md)
resolves executable XIP references using `0x0c000100`. The single-base claim below
needs reconciliation with XIP and RAM initialization regions before using its
absolute calls for power-management analysis.

**2026-09-30, Agent_b.** Closes the enabler for H01 CFW feature authoring (T-4312 BLE gallery-index,
T-4327 audio streaming) and precise LCD pin extraction. The deferred instruction-level arc from
T-3972 (which decrypted + did a structural breakdown but stopped short of pi32 disasm) is now open.

## Outcome

The `kagaimiq/ghidra-jieli` processor module is installed in Ghidra 12.1.4 on the GPU box, and it
disassembles the H01 (QX7409 / AC707N / BR35) firmware correctly. The ISA is **pi32v2**, confirmed
empirically. Decompilation runs and is clean for the implemented instruction set, but the module is
early-stage and leaves opcode gaps, so some functions truncate at undefined instructions. That gap is
the one caveat downstream RE must plan around.

## Where things live (the GPU box, RE-only box)

- SLEIGH module: `~/tools/ghidra_12.1.4_PUBLIC/Ghidra/Processors/JieLi/` (pi32.sla, pi32v2.sla,
  q32s.sla all compiled). JDK21 at `~/tools/jdk-21.0.12.1+1` (export JAVA_HOME + PATH; java is not on
  PATH by default). The `support/sleigh` and `support/analyzeHeadless` scripts arrived non-executable,
  so invoke them with `bash`.
- Toolkit clone: `~/badge-fw-re/jieli-ble-badge-research` (ElectronicCats).
- Decrypted app: `~/badge-fw-re/decrypted/H01_app_plain_canonical.bin`, 1,020,320 B, entropy 7.022,
  sha256 `ca918d559fe0790d7e3a8e4859d422f157f9e4d33ce40de6492158ec0eaa5378`. Byte-exact to T-3972's
  canonical app_plain (len + entropy match the firmware/decrypted/README table to the digit).
- Saved Ghidra project (keeper, disassembled + string pointers seeded):
  `~/badge-fw-re/h01proj.rep`, program `H01_app_plain_canonical.bin`, language pi32v2:LE:32:default,
  load base `0x00019b34`.

## The two facts that were unknown before this ticket

### 1. Load base = 0x00019b34

T-3972 worked at the string/structural level and never established the CPU load base. Derived here
empirically by pointer analysis: scan every 4-byte-aligned u32 in the app_plain, and find the base B
at which the most constants equal `B + (a C-string start offset)`, i.e. resolve as string pointers.
The peak is razor-sharp: base `0x19b34` resolves 541 of 581 string starts, while `0x19b30` and
`0x19b38` collapse to 47 and 159, and every round number (0, 0x2000, 0x1000000, 0x12000000...) scores
0 to 3. The reset vector confirms it independently: file offset 0 is `ee ff 00 0e 10 00` =
`mov sp,#0x100e00`, followed by `mov ssp,#0x100e00`, which is exactly a firmware entry setting up the
stack. So byte 0 of the canonical app_plain maps to CPU address 0x19b34, and code proper appears to
start a little above (there is a ~0x4CC header/vector region below the round 0x1a000).

### 2. ISA = pi32v2, not pi32

Loaded the same bytes at the same base under both languages. pi32v2 flow-disassembles from the entry
into a coherent 101-instruction function and finds 9 functions with a resolved call graph. pi32
follows flow for exactly 1 instruction from the entry and finds 0 functions. The disassembly under
pi32v2 is textbook JieLi: `push rets` / `pop {pc,N}` / `rts` frames, `lw`/`sw`/`lh.z`/`sxth`
loads and stores, `call 0xADDR` / `goto 0xADDR`, and a memset-like helper at 0x1e434 called with a
(buf, val=0, count) signature. This matches the memory note `jieli-gpio-encoding-lcd-struct-re` and
the T-4414 premise.

## Decrypt recipe (reproduce the app_plain from the OEM OTA image)

Validation-driven, so no guessing between the two documented bases (0x1000 for a raw flash dump vs
0x2000 for the OTA flash.bin). The E87 OTA image plus its committed app_plain is a known-good pair;
the carve that reproduces it byte-for-byte was then applied to the H01.

1. Parse the JLUFW container (Qix wrapper, 27 B, then a 0x40 header + 0x50-per-entry table, all
   XOR'd with key 0xFFFF via `jl_enc_cipher`). Take the `flash.bin` entry (H01: inner offset 1024,
   size 1,101,824).
2. SFC-descramble: `jl_sfc_cipher(flash_bin, off=0x2000, len=rest, base=0x2000, key=0x9847)`, the
   per-32-byte-block CRC16-0x1021 LFSR XOR, seed `key ^ (((o - base) >> 2) & 0xFFFF)`.
3. The plaintext app body sits at +256 into that decrypted app area (the 256 B app_dir_head is
   stripped). Take 1,020,320 bytes. Chipkey 0x9847 is the name-badge / E87 family key and ships in
   the image's own isd_config.ini.

Scripts used are in the session scratchpad (validate_decrypt.py, base_finder2.py, HVerify2.java);
the durable method is the three steps above plus the toolkit at `~/badge-fw-re/jieli-ble-badge-research`.

## Caveat: pi32v2 SLEIGH is early-stage

The module author flags pi32v2 as "very early stage" (its .sla is 8 KB vs pi32's 24 KB). In practice:
group7 instructions, some parallel-execution encodings, and various flag/stack ops are undefined.
Effects seen: constant-propagation threw "Not a valid Address" on one instruction, and two of four
sampled functions decompiled to `halt_baddata()` where flow hit an undefined opcode. Clean functions
decompile fine (e.g. `FUN_0001e596` → `return (int)(short)((param_2 + 1) - param_1);`). So the
workflow for T-4312 / T-4327 / pin extraction is: rely on the disassembly for structure and
call-graph navigation, expect local gaps at unimplemented opcodes, and fill those by hand (or extend
the .sinc files) where a target function lands on one.

## Verify summary (all passed)

- 3 languages compiled, module registered, H01 imported at 0x19b34 under pi32v2.
- Entry disassembles as the stack-setup reset vector; 9 functions, coherent call graph.
- String references resolve: 503 string pointers recovered from pointer tables (e.g. -> "bt_test"),
  15+ strings carry Ghidra xrefs after seeding. st77916 specifically is not reached by a plain
  absolute pointer (it is a registration-table symbol), so the string-xref proof rests on the other
  503; the base is proven independently by the 541-pointer peak and the reset vector.
- Decompiler runs (4/4), clean for implemented ops, truncates at undefined ones (documented caveat).

## Next (downstream, now unblocked)

- T-4312: locate the swipe handler's display-set function and the AE01 (0000ae00) RCSP dispatch table
  to add a set-display-index command. Navigate via the disassembly; the display/panel path is where
  the st77916 references live.
- Pin extraction: find `lcd_spi_data` by xref to resolve the real LCD GPIO struct against the demo
  pins the CFW currently inherits (h01-board-profile/README.md).
- T-4327: RE the audio_dac feed for the PCM-to-DAC streaming route.
