#!/usr/bin/env python3
"""Unicorn proof for the raw battery-mV hook stub (T-3973 rider de-risk).

Executes the appended stub (VMA 0x8465c0 in r09_battery.bin) against a mock vbat and
verifies, WITHOUT hardware:
  1. emits exactly ONE `a1 07` packet = [a1,07, vbat(LE), 0*11, checksum], checksum by
     the firmware's OWN FUN_00828b94 (executed for real);
  2. leaves r5 = vbat and r2 = 0x18 (the two displaced instructions' effects, so the
     %-computation continues identically at 0x82767c);
  3. preserves callee-saved r4/r6/r7 (AAPCS);
  4. returns to 0x82767c (the pc-relative ldr; %-path continues as stock).
Stubbed in emulated memory only: FUN_0082c8ac (send -- captured, not executed).
FUN_00828b94 (checksum) runs for real.
"""
import struct, sys
from unicorn import *
from unicorn.arm_const import *

BASE = 0x824cac
STUB = 0x8465c0
RET  = 0x82767c          # instruction after the hooked bl (stub must return here)
HOOK = 0x827678          # the patched `bl <stub>` site
SEND = 0x82c8ac          # FUN_0082c8ac (A1 send) -- capture + return
VBAT = 0xABCD            # mock raw vbat (LE bytes cd ab -> obvious byte-order check)

img = bytearray(open(sys.argv[1] if len(sys.argv) > 1 else "r09_battery.bin", "rb").read())

FLASH_BASE, FLASH_SIZE = 0x00824000, 0x24000
SRAM_BASE,  SRAM_SIZE  = 0x20030000, 0x10000
SP = 0x20037000

uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
uc.mem_map(FLASH_BASE, FLASH_SIZE)
uc.mem_map(SRAM_BASE, SRAM_SIZE)
uc.mem_write(FLASH_BASE + (BASE - FLASH_BASE), bytes(img))

# stub the send in emulated memory only (real flash file untouched):
uc.mem_write(SEND, bytes.fromhex("7047"))        # bx lr (packet captured by the hook below)

uc.reg_write(UC_ARM_REG_SP, SP)
uc.reg_write(UC_ARM_REG_R0, VBAT)                # r0 = raw vbat (param_1 at 0x827678)
uc.reg_write(UC_ARM_REG_R4, 0x44444444)
uc.reg_write(UC_ARM_REG_R5, 0x55555555)
uc.reg_write(UC_ARM_REG_R6, 0x66666666)
uc.reg_write(UC_ARM_REG_R7, 0x77777777)
uc.reg_write(UC_ARM_REG_LR, RET | 1)             # thumb return target (as `bl stub` would set)

cap = {}
def on_code(u, address, size, ud):
    a = address & ~1
    if a == SEND:
        r0 = u.reg_read(UC_ARM_REG_R0)
        cap["pkt"] = bytes(u.mem_read(r0, 16))
        cap["send_calls"] = cap.get("send_calls", 0) + 1
    if a == RET:
        cap["returned_pc"] = a
        u.emu_stop()
uc.hook_add(UC_HOOK_CODE, on_code)

# entry: "stub" (default) jumps straight to the stub at STUB with lr preset; "hook" starts
# at the patched bl itself, proving the hook reaches its stub (any stub VMA, e.g. the
# combined image) and that the bl-set lr returns correctly.
ENTRY = sys.argv[2] if len(sys.argv) > 2 else "stub"
uc.emu_start((HOOK if ENTRY == "hook" else STUB) | 1, 0xFFFFFFFE, count=4000)

pkt = cap.get("pkt")
r2 = uc.reg_read(UC_ARM_REG_R2)
r4 = uc.reg_read(UC_ARM_REG_R4)
r5 = uc.reg_read(UC_ARM_REG_R5)
r6 = uc.reg_read(UC_ARM_REG_R6)
r7 = uc.reg_read(UC_ARM_REG_R7)
pc = cap.get('returned_pc', uc.reg_read(UC_ARM_REG_PC))

expect = bytes([0xA1, 0x07]) + struct.pack("<H", VBAT) + bytes(11)
expect += bytes([sum(expect) & 0xFF])
print("emitted packet :", pkt.hex() if pkt else None)
print("expected packet:", expect.hex())
print(f"send_calls={cap.get('send_calls')}  r2={r2:#x}  r5={r5:#x}  pc={pc:#x}")
print(f"r4={r4:#x} r6={r6:#x} r7={r7:#x}")

ok = True
def chk(cond, msg):
    global ok; ok &= bool(cond); print("  [%s] %s" % ("OK" if cond else "!!", msg))

chk(cap.get("send_calls") == 1, "exactly one A1 send")
chk(pkt == expect, "packet == a1 07 + vbat(LE) + firmware checksum")
chk(r5 == VBAT, "r5 = vbat (displaced `mov r5,r0` effect)")
chk(r2 == 0x18, "r2 = 0x18 (displaced `movs r2,#0x18` effect)")
chk((r4, r6, r7) == (0x44444444, 0x66666666, 0x77777777), "r4/r6/r7 preserved (AAPCS)")
chk((pc & ~1) == RET, "returned to 0x82767c (%-computation continues)")
print("\nEMULATION PROOF:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
