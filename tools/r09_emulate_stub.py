#!/usr/bin/env python3
"""Unicorn emulation proof for the raw-PPG hook stub (T-3973 de-risk).

Executes the appended stub (VMA 0x8465c0 in r09_rawppg.bin) against a mock context
and verifies, WITHOUT hardware:
  1. it emits exactly ONE a1 06 packet = [a1,06, rawA(LE), rawB(LE), 0*9, checksum],
     with the checksum computed by the firmware's OWN FUN_00828b94 (executed for real);
  2. it preserves callee-saved r4-r7 (AAPCS) across the whole stub;
  3. it runs the displaced timestamp call FUN_008339b2 and returns its result in r0;
  4. it returns to 0x835c0a (the instruction after the hooked bl), i.e. the HR path
     continues exactly as stock.
Stubbed (patched to a return in emulated memory, real flash untouched): FUN_0082c8ac
(the A1 send -- captured, not executed) and FUN_008339b2 (mock timestamp). FUN_00828b94
(checksum) executes for real.
"""
import struct, sys
from unicorn import *
from unicorn.arm_const import *

BASE = 0x824cac
STUB = 0x8465c0
RET  = 0x835c0a          # instruction after the hooked bl (stub must return here)
HOOK = 0x835c06          # the patched `bl <stub>` site
SEND = 0x82c8ac          # FUN_0082c8ac (A1 send) -- capture + return
TS   = 0x8339b2          # FUN_008339b2 (timestamp) -- mock return 0x7b

img = bytearray(open(sys.argv[1] if len(sys.argv) > 1 else "r09_rawppg.bin", "rb").read())

FLASH_BASE, FLASH_SIZE = 0x00824000, 0x24000
SRAM_BASE,  SRAM_SIZE  = 0x20030000, 0x10000
SP     = 0x20037000
RAWA_P = 0x20031000
RAWB_P = 0x20031010
RAWA, RAWB = 0xABCD, 0x1234

uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
uc.mem_map(FLASH_BASE, FLASH_SIZE)
uc.mem_map(SRAM_BASE, SRAM_SIZE)
uc.mem_write(FLASH_BASE + (BASE - FLASH_BASE), bytes(img))

# stub the two external calls in EMULATED memory only (real flash file untouched):
uc.mem_write(TS,   bytes.fromhex("7b207047"))   # movs r0,#0x7b ; bx lr
uc.mem_write(SEND, bytes.fromhex("7047"))        # bx lr  (packet captured by the hook below)

# mock context: r7 = &rawA ; original [sp+0x28] = &rawB (stub reads it at [sp_final+0x4c])
uc.mem_write(RAWA_P, struct.pack("<H", RAWA))
uc.mem_write(RAWB_P, struct.pack("<H", RAWB))
uc.mem_write(SP + 0x28, struct.pack("<I", RAWB_P))

uc.reg_write(UC_ARM_REG_SP, SP)
uc.reg_write(UC_ARM_REG_R4, 0x44444444)
uc.reg_write(UC_ARM_REG_R5, 0x55555555)
uc.reg_write(UC_ARM_REG_R6, 0x66666666)
uc.reg_write(UC_ARM_REG_R7, RAWA_P)              # r7 = &rawA (also a callee-saved reg)
uc.reg_write(UC_ARM_REG_LR, RET | 1)             # thumb return target

cap = {}
def on_code(u, address, size, ud):
    a = address & ~1
    if a == SEND:
        r0 = u.reg_read(UC_ARM_REG_R0)
        cap["pkt"] = bytes(u.mem_read(r0, 16))
        cap["send_calls"] = cap.get("send_calls", 0) + 1
    if a == RET:                     # stub returned here -> stop before real HR code
        cap["returned_pc"] = a
        u.emu_stop()
uc.hook_add(UC_HOOK_CODE, on_code)

# entry: "stub" (default) jumps straight to the stub at STUB with lr preset; "hook" starts
# at the patched bl itself, proving the hook reaches its stub (any stub VMA, e.g. the
# combined image) and that the bl-set lr returns correctly.
ENTRY = sys.argv[2] if len(sys.argv) > 2 else "stub"
uc.emu_start((HOOK if ENTRY == "hook" else STUB) | 1, 0xFFFFFFFE, count=4000)

# ---- checks ----
pkt = cap.get("pkt")
r0 = uc.reg_read(UC_ARM_REG_R0)
r4 = uc.reg_read(UC_ARM_REG_R4)
r5 = uc.reg_read(UC_ARM_REG_R5)
r6 = uc.reg_read(UC_ARM_REG_R6)
r7 = uc.reg_read(UC_ARM_REG_R7)
pc = cap.get('returned_pc', uc.reg_read(UC_ARM_REG_PC))

expect = bytes([0xA1, 0x06]) + struct.pack("<H", RAWA) + struct.pack("<H", RAWB) + bytes(9)
expect += bytes([sum(expect) & 0xFF])
print("emitted packet :", pkt.hex() if pkt else None)
print("expected packet:", expect.hex())
print(f"send_calls={cap.get('send_calls')}  r0(ts)={r0:#x}  pc={pc:#x}")
print(f"r4={r4:#x} r5={r5:#x} r6={r6:#x} r7={r7:#x}")

ok = True
ok &= cap.get("send_calls") == 1;                              print("  [%s] exactly one A1 send" % ("OK" if cap.get("send_calls")==1 else "!!"))
ok &= pkt == expect;                                           print("  [%s] packet == a1 06 + raw + firmware checksum" % ("OK" if pkt==expect else "!!"))
ok &= r0 == 0x7b;                                              print("  [%s] r0 = timestamp result (displaced call ran)" % ("OK" if r0==0x7b else "!!"))
ok &= (r4,r5,r6,r7) == (0x44444444,0x55555555,0x66666666,RAWA_P); print("  [%s] r4-r7 preserved (AAPCS)" % ("OK" if (r4,r5,r6,r7)==(0x44444444,0x55555555,0x66666666,RAWA_P) else "!!"))
ok &= (pc & ~1) == RET;                                        print("  [%s] returned to 0x835c0a (HR path continues)" % ("OK" if (pc&~1)==RET else "!!"))
print("\nEMULATION PROOF:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
