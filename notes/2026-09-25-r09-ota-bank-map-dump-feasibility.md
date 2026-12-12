# R09 OTA bank map + dump-CFW feasibility (RE 2026-09-25)

Read-only RE (grep over the GPU box `~/tools/r09_decomp.c` + `r09.bin`, base 0x824cac preserved; no ring/BLE/Ghidra-write). Image = RT09_3.10.21_251107; **ring runs 3.10.22, one patch ahead — re-verify `DAT_0082d168` on the 3.10.22 image before trusting for any flash.**

## Flash map (XIP base 0x00800000, 512 KB)

| Region | Base | Size | Notes |
|---|---|---|---|
| OEM / boot config | 0x800000 | | read via ROM `func_0x00007638`; boot-info + MAC (0x801409) |
| **Bank0 (ACTIVE / exec)** | ~0x820000 (link 0x824cac) | 0x24000 | the running image; QRing wrapper magic 0x81BDC3E5 @ 0x824cac; code 0x8250fc–0x8465c0 |
| **Bank1 (OTA write target)** | **0x0084e000** | **0x24000** (→0x872000) | where every OTA/DFU write lands (fixed constant) |
| FTL / NV | 0x872000 | 8 KB ring + 0x874000–0x87d000 | bond keys, calib, `m_ota_write_flag_id`; partition table @ file 0x1f4a4 |

Ignore the factory `TP_FILE` region @ 0x850000 (diag flash cmd, precondition `FUN_008323e4()` hard-returns 0 = dead path in this build).

## The 3 unknowns

1. **Bank bases + size.** OTA target is a FIXED constant `DAT_0082d168 = 0x0084e000` (referenced once, decomp line 2872, in the opcode-3 OTA data writer `FUN_0082cf2e`). Size bound `DAT_0082d164 = 0x21851` → init check `len-0x2800 < 0x21851` ⇒ max len 0x24051 ≈ the 0x24000 gap to FTL. Required first word `DAT_0082d16c = 0x81BDC3E5` (QRing wrapper magic). HIGH confidence.
2. **Active-bank selector.** The app does NOT compute one — it always writes OTA to 0x84e000. Active/inactive is decided by the ROM bootloader from boot-info (0x800000) + `m_ota_write_flag_id` (FTL id, string @ 0x82d150). OTA dispatcher `FUN_0082db52` over 0xbc/CRC16-MODBUS frames (QRing DFU on char de5bf72a): op1 start `FUN_0082ce84`, op2 init `FUN_0082ce96`, op3 data `FUN_0082cf2e` (erase `FUN_0082824c` + write `FUN_008282f4` at off+0x84e000), op5 finalize `FUN_0082d0a2` → set flag `FUN_00828432` + ROM reset `FUN_0082617c`.
3. **Safe read.** Inactive bank is XIP-mapped, plain memcpy from 0x84e000+off works. Safest = firmware's own mutex-guarded reader **`FUN_008282be(dest, flash_addr, len)` @ 0x8282be** (grabs flash-bus mutex, calls ROM read `func_0x0000736c`). HIGH confidence.

**Dump length:** full bank 0x24000 always safe; exact staged size = u32 @ 0x84e000+0x08 (= filesize−0x50) or nested payload_len @ +0x58 (= filesize−0x450). Magic ≠ 0x81BDC3E5 ⇒ bank erased/empty.

## FEASIBILITY CONCLUSION — dump-CFW is very likely self-defeating; use SWD instead

The single fixed OTA slot (0x84e000) + single link base (0x824cac) strongly indicate **copy-based OTA**: the bootloader copies the staged image down to the exec region on reboot (a single-linked XIP image cannot run from the 0x84e000 slot without a copy or SPIC remap). Consequence for the dump-first plan:

- 3.10.22 currently lives in the exec region (running) and, as a copy, in the 0x84e000 staging slot (from when it was OTA'd).
- Flashing a dump-CFW writes it into 0x84e000 (overwriting the staged 3.10.22), then the bootloader copies it over the running 3.10.22 in exec. **The dumper only runs after both copies of 3.10.22 are gone**, so it reads a copy of itself. A CFW cannot dump what its own install overwrites.
- This holds regardless of copy-vs-remap-A/B: any flash writes the same fixed slot that would hold a retained copy.

**Clean path to preserve 3.10.22 = SWD wire-dump of the running firmware BEFORE any flash** (exec region IS 3.10.22; recovery plan already has `savemem 0x00800000 0x80000`). Needs the recovery-net hardware (paused on procurement). Zero flash risk; also disambiguates copy-vs-A/B.

**Recommendation:** drop the dump-CFW. Either (a) SWD-dump 3.10.22 first once recovery hardware is in hand, then flash; or (b) accept the loss and flash PPG first (nice-to-have per the operator; another ring gives fresh stock FW anyway). Surfaced to the operator 2026-09-25.

## Reusable for the PPG/battery flash (not just the dump)
The PPG/combined CFW is written to the SAME 0x84e000 slot by the DFU flasher; the wrapper size fields (+0x08 / +0x58) and magic 0x81BDC3E5 are the integrity fields `r09_build_*.py` already patches. `FUN_008282be` is the safe flash reader if any future stub needs to read flash.

CAVEATS: exact aligned bank0 base, config/bank0 boundary, and copy-vs-ping-pong need the ROM bootloader (SWD dump of 0x0000xxxx) or a full 512 KB SWD read. None blocks the PPG flash.
