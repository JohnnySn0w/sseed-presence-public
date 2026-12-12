#!/usr/bin/env python3
"""R09 raw-PPG CFW builder -- OPTION 4 (BC / de5bf729 egress). T-3973.

WHY option 4 (see sseed-presence note "EGRESS RESOLVED", 2026-09-27):
  The SEND_FN ring (FUN_0082c8ac) is ROM-drained and a1 frames never reach BLE
  through it (options 1 & 2 are dead). But FUN_0082c4e0 (@0x82c4e0) is an
  overlay-resident, UNGATED GATT-notify to de5bf729 (the big-data channel),
  egress PROVEN by the working r09_full_sync big-data path. We reuse the
  realtime-HR emitter FUN_00826aaa (confirmed the realtime PPG/HR path, runs
  every timer tick with 0x209ccc fresh from ROM/DMA) as the tick, but emit the
  raw optical sample as a BC frame via FUN_0082c4e0 instead of via SEND_FN.

HOOK: same relocatable bl-site option 2 used -- the a1-01 send
  `bl 0x82c8ac` @VMA 0x826b04 inside FUN_00826aaa. Replace with `bl <stub>`.
  On entry r0 = &a1-01 packet (set by `add r0,sp,#4` @0x826b02, absolute, valid
  across our push). The stub:
    1. performs the DISPLACED a1-01 send first (bl 0x82c8ac, r0 still valid) so
       a1-01's bytes/timing are byte-identical to stock;
    2. reads the live optical sample from *(0x826fe4)=0x209ccc (ch0 u32 @+0,
       ch1 u32 @+4);
    3. builds a 14-byte big-data frame  BC F0 08 00 <crc16 lo> <crc16 hi>
       <ch0 u32 LE> <ch1 u32 LE>  (crc left 0 -- our poller does not validate;
       opcode 0xF0 is private/unused so it will not collide with a stock sync);
    4. emits via FUN_0082c4e0(&frame, 14) -> notify on de5bf729;
    5. returns to 0x826b08 via pop {..,pc} (LR from the `bl <stub>`).
  Cortex-M0 / ARMv6-M: Thumb-1 only, word loads word-aligned, halfword stores at
  even offsets (payload placed at 6/8/10/12), no unaligned str.

  Emit unconditional each tick (matches option 2's structure; during a realtime-HR
  session 0x209ccc is always fresh). A realtime-active gate (FUN_008279f6) is a
  possible refinement if on-target shows stale frames in a non-optical a1 sub-mode.

⚠ KEY ON-TARGET RISK to validate at flash time (with recovery net): calling
  FUN_0082c4e0 -> func_0x00003622 (ROM GATT notify) from the a1 timer-tick context.
  Stock calls FUN_0082c4e0 from the big-data command handlers (task context);
  the tick may be a different context. If it misbehaves, fall back to enqueuing
  via the big-data ring (FUN_0082c9b0). This is why we do NOT flash without a
  recovery net + explicit the operator go.

OFFLINE-VERIFIED (SHA/body-sum/payload_len self-checks + untouched-path diff +
unicorn emulation of the stub). This script NEVER flashes.
"""
import sys, os, struct, hashlib
sys.path.insert(0, os.path.expanduser("~/kslib"))
from keystone import Ks, KS_ARCH_ARM, KS_MODE_THUMB
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

BASE      = 0x824cac
HOOK_VMA  = 0x826b04          # the a1-01 send `bl 0x82c8ac` to displace
DISP_TGT  = 0x82c8ac          # displaced instruction target (a1-01 send), preserved
RET_VMA   = 0x826b08          # instruction after the hooked bl (pop-return target)
EMIT_FN   = 0x82c4e0          # FUN_0082c4e0(&frame,len) -> de5bf729 notify (ungated)
PTR_LIT   = 0x826fe4          # literal holding &raw_sample_buf (= *0x826fe4 = 0x209ccc)
OPCODE    = 0xF0              # private big-data opcode for raw PPG
STOCK_SHA = "f91a0a0f78d5ce020727e517a426376c1036ff627db0ddfedce8534b302b8a54"
HOOK_ORIG = "05f0d2fe"        # stock bytes at HOOK_VMA (bl 0x82c8ac)

def v2f(v): return v - BASE

def sha_over(d):
    H = 0x50
    payload_len = struct.unpack_from("<I", d, H+8)[0]
    seg1 = d[H+12 : H+12+360]
    seg2 = d[H+404 : H+404+348]
    seg3 = d[H+1008 : H+1008 + 16 + payload_len]
    return hashlib.sha256(seg1 + seg2 + seg3).digest()

def body_sum(d):
    return sum(d[0x50:]) & 0xffffffff

def build_stub_asm(stub_vma):
    # push preserves callee-saved regs (r7 = HR struct, used after return).
    # displaced a1-01 send FIRST (consumes r0=&a1-01 pkt from entry).
    # frame buffer @sp: BC F0 08 00 00 00 <ch0 u32 LE> <ch1 u32 LE>  (14 bytes).
    # ptr 0x826fe4 built Thumb-1-only; payload via strh at even offsets (M0: no
    # unaligned str).
    return f"""
        push {{r4,r5,r6,r7,lr}}
        bl   #{hex(DISP_TGT)}
        sub  sp, #0x10
        mov  r4, sp
        movs r5, #0x82
        lsls r5, r5, #8
        adds r5, #0x6f
        lsls r5, r5, #8
        adds r5, #0xe4
        ldr  r5, [r5, #0]
        movs r0, #0xbc
        strb r0, [r4, #0]
        movs r0, #{OPCODE}
        strb r0, [r4, #1]
        movs r0, #8
        strb r0, [r4, #2]
        movs r0, #0
        strb r0, [r4, #3]
        strb r0, [r4, #4]
        strb r0, [r4, #5]
        ldr  r0, [r5, #0]
        strh r0, [r4, #6]
        lsrs r1, r0, #16
        strh r1, [r4, #8]
        ldr  r0, [r5, #4]
        strh r0, [r4, #10]
        lsrs r1, r0, #16
        strh r1, [r4, #12]
        mov  r0, r4
        movs r1, #14
        bl   #{hex(EMIT_FN)}
        add  sp, #0x10
        pop  {{r4,r5,r6,r7,pc}}
    """

def emulate(d, stub_vma):
    """Unicorn: run the stub, stub out DISP_TGT + EMIT_FN, capture the frame
    handed to FUN_0082c4e0 and confirm it matches the seeded optical sample."""
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
    from unicorn.arm_const import (UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
                                   UC_ARM_REG_R0, UC_ARM_REG_R1)
    CH0, CH1 = 0x0003ABCD, 0x00012345      # seeded 24/17-bit optical values
    SRAM_BUF = 0x209ccc
    code_base = BASE & ~0xfff
    code = bytes(d)
    # map code region (aligned, padded)
    csize = ((len(code) + (BASE - code_base) + 0xfff) & ~0xfff)
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    uc.mem_map(code_base, csize)
    uc.mem_write(BASE, code)
    uc.mem_map(0x209000, 0x2000)                      # SRAM window incl 0x209ccc
    uc.mem_write(SRAM_BUF, struct.pack("<II", CH0, CH1))
    STACK = 0x30000000
    uc.mem_map(STACK - 0x2000, 0x4000)
    uc.reg_write(UC_ARM_REG_SP, STACK)
    uc.reg_write(UC_ARM_REG_LR, RET_VMA | 1)          # stub pop returns here -> stop
    uc.reg_write(UC_ARM_REG_R0, STACK + 0x100)        # fake &a1-01 pkt for DISP_TGT

    captured = {}
    def hook(uc_, addr, size, u):
        pc = addr & ~1
        if pc == (DISP_TGT & ~1):
            captured["disp_called"] = True
            uc_.reg_write(UC_ARM_REG_PC, (uc_.reg_read(UC_ARM_REG_LR)) | 1)
        elif pc == (EMIT_FN & ~1):
            ptr = uc_.reg_read(UC_ARM_REG_R0)
            ln = uc_.reg_read(UC_ARM_REG_R1)
            captured["frame"] = bytes(uc_.mem_read(ptr, ln))
            captured["len"] = ln
            uc_.reg_write(UC_ARM_REG_PC, (uc_.reg_read(UC_ARM_REG_LR)) | 1)
    uc.hook_add(UC_HOOK_CODE, hook)
    uc.emu_start(stub_vma | 1, RET_VMA & ~1, count=200)

    assert captured.get("disp_called"), "displaced a1-01 send was not called"
    frame = captured.get("frame")
    assert frame is not None, "FUN_0082c4e0 was never called"
    exp = bytes([0xBC, OPCODE, 0x08, 0x00, 0x00, 0x00]) + struct.pack("<II", CH0, CH1)
    assert captured["len"] == 14, f"emit len {captured['len']} != 14"
    assert frame == exp, f"frame mismatch:\n got {frame.hex()}\n exp {exp.hex()}"
    return CH0, CH1, frame

def main():
    inp, outp = sys.argv[1], sys.argv[2]
    d = bytearray(open(inp, "rb").read())
    stock = bytes(d)
    orig_size = len(d)
    print(f"input {inp}  size {orig_size} (0x{orig_size:x})  EOF VMA 0x{BASE+orig_size:08x}")

    got = sha_over(d).hex(); stored = d[0x1c4:0x1e4].hex()
    print(f"stock recomputed SHA {got}\nstock stored     SHA {stored}")
    assert got == stored == STOCK_SHA, "stock SHA mismatch -> abort (seg math wrong)"
    print("[check a] stock SHA OK")
    assert d[v2f(HOOK_VMA):v2f(HOOK_VMA)+4].hex() == HOOK_ORIG, \
        f"hook site not stock: {d[v2f(HOOK_VMA):v2f(HOOK_VMA)+4].hex()}"
    print(f"[check a2] hook site 0x{HOOK_VMA:08x} stock bytes {HOOK_ORIG} (bl 0x{DISP_TGT:x}) OK")
    # sanity: the pool literal really holds 0x209ccc
    ptr_val = struct.unpack_from("<I", d, v2f(PTR_LIT))[0]
    assert ptr_val == 0x209ccc, f"pool @0x{PTR_LIT:x} = 0x{ptr_val:x} != 0x209ccc"
    print(f"[check a3] *0x{PTR_LIT:x} = 0x{ptr_val:08x} (optical buffer) OK\n")

    ks = Ks(KS_ARCH_ARM, KS_MODE_THUMB); cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    stub_vma = BASE + orig_size
    assert stub_vma % 4 == 0, f"stub base 0x{stub_vma:x} not 4-aligned"
    stub, _ = ks.asm(build_stub_asm(stub_vma), stub_vma)
    stub = bytes(stub)
    print(f"stub @0x{stub_vma:08x}  {len(stub)} bytes ({stub.hex()})")
    for i in cs.disasm(stub, stub_vma):
        print(f"   {i.address:08x}  {i.mnemonic:6} {i.op_str}")

    hook, _ = ks.asm(f"bl #{hex(stub_vma)}", HOOK_VMA); hook = bytes(hook)
    assert len(hook) == 4, f"hook not 4 bytes: {hook.hex()}"
    print(f"\nhook @0x{HOOK_VMA:08x}: {HOOK_ORIG} -> {hook.hex()}")
    for i in cs.disasm(hook, HOOK_VMA):
        print(f"   {i.address:08x}  {i.mnemonic:6} {i.op_str}")

    d[v2f(HOOK_VMA):v2f(HOOK_VMA)+4] = hook
    d += stub
    new_size = len(d)
    struct.pack_into("<I", d, 0x58, new_size - 0x450)
    d[0x52] &= ~0x80
    d[0x1c4:0x1e4] = sha_over(d)
    struct.pack_into("<I", d, 0x0c, body_sum(d))

    assert sha_over(d).hex() == d[0x1c4:0x1e4].hex(), "SHA self-check FAILED"
    assert struct.unpack_from("<I", d, 0x0c)[0] == body_sum(d), "body-sum FAILED"
    assert struct.unpack_from("<I", d, 0x58)[0] == new_size - 0x450, "payload_len FAILED"
    print(f"\nnew size {new_size} (0x{new_size:x})  grew {new_size-orig_size} B")
    print(f"[check b] new SHA @0x1c4 = {d[0x1c4:0x1e4].hex()} (self-check OK)")
    print(f"[check c] payload_len @0x58 = 0x{new_size-0x450:x} (self-check OK)")
    print(f"[check c2] body-sum @0x0c = 0x{body_sum(d):08x} (self-check OK)")
    print(f"not_ready @0x52 = 0x{d[0x52]:02x} (bit7 cleared)")

    HDR = set(range(0x0c,0x10)) | set(range(0x1c4,0x1e4)) | {0x52} | set(range(0x58,0x5c))
    HOOKB = set(range(v2f(HOOK_VMA), v2f(HOOK_VMA)+4))
    diffs = [i for i in range(orig_size) if d[i] != stock[i]]
    unexpected = [i for i in diffs if i not in HDR and i not in HOOKB]
    print(f"\n[check d] bytes changed in [0,orig_size): {len(diffs)} (hook=4, header={len(HDR)}); "
          f"unexpected={len(unexpected)}")
    assert not unexpected, f"UNEXPECTED byte changes: {[hex(x) for x in unexpected]}"
    a0, a1 = v2f(0x826aae), v2f(0x826b02)
    assert d[a0:a1] == stock[a0:a1], "a1-01 build block changed!"
    print("[check d] a1-01 build+egress path (0x826aae..0x826b02) byte-identical; only hook @0x826b04 rewritten")

    ch0, ch1, frame = emulate(d, stub_vma)
    print(f"\n[check e] unicorn: displaced a1-01 send fired; FUN_0082c4e0 called with a 14B frame")
    print(f"          seeded ch0=0x{ch0:x} ch1=0x{ch1:x}")
    print(f"          frame = {frame.hex()}  (BC F0 08 00 <crc16> <ch0 LE u32> <ch1 LE u32>)")

    open(outp, "wb").write(d)
    print(f"\nwrote {outp} ({new_size} bytes)  sha256={hashlib.sha256(bytes(d)).hexdigest()}")

if __name__ == "__main__":
    main()
