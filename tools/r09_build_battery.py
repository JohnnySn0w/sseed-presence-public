#!/usr/bin/env python3
"""R09 raw battery-mV CFW patch builder (T-3973 rider).

Hook: replace `mov r5,r0`(0x827678) + `movs r2,#0x18`(0x82767a) [4B, both position-
independent] in FUN_00827674 (the battery voltage->% curve) with `bl <stub>`. r0 at
that point = the RAW pre-% battery voltage (param_1). The appended stub emits an
`a1 07` 16-byte packet carrying r0 (raw vbat, u16 LE), then REDOES the two displaced
instructions (r5=vbat, r2=0x18) and returns to 0x82767c so the %-computation continues
unchanged. Mirrors r09_build_rawppg.py (same integrity-regen). lr is safe here (the
function's entry `push {r4,r5,lr}` @0x827674 already saved the real return).

Offline-verify with r09_emulate_battery.py. FLASH REMAINS RESERVED (2nd R09 + go).
"""
import sys, struct, hashlib
from keystone import Ks, KS_ARCH_ARM, KS_MODE_THUMB
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

BASE     = 0x824cac
HOOK_VMA = 0x827678          # `mov r5,r0` + `movs r2,#0x18` (4B) to displace
RET_VMA  = 0x82767c          # continue here (the pc-relative ldr; NOT displaced)
CKSUM_FN = 0x828b94          # FUN_00828b94(buf,len)->uxtb sum
SEND_FN  = 0x82c8ac          # FUN_0082c8ac(&pkt16) A1 TX enqueue (gates on connect)
SUBTYPE  = 0x07              # new A1 subtype for raw vbat (06 = raw PPG)
STOCK_SHA = "f91a0a0f78d5ce020727e517a426376c1036ff627db0ddfedce8534b302b8a54"


def v2f(v):
    return v - BASE


def sha_over(d):
    H = 0x50
    payload_len = struct.unpack_from("<I", d, H + 8)[0]
    seg1 = d[H + 12: H + 12 + 360]
    seg2 = d[H + 404: H + 404 + 348]
    seg3 = d[H + 1008: H + 1008 + 16 + payload_len]
    return hashlib.sha256(seg1 + seg2 + seg3).digest()


def body_sum(d):
    return sum(d[0x50:]) & 0xffffffff


def stub_asm():
    """Stub source (absolute bl targets, so it assembles at any append VMA)."""
    # ---- stub: emit a1 07 [raw vbat], then redo the 2 displaced insns, return to 0x82767c ----
    return f"""
        push {{r4, lr}}
        mov  r4, r0
        sub  sp, #0x10
        mov  r1, sp
        movs r0, #0
        str  r0, [r1, #0]
        str  r0, [r1, #4]
        str  r0, [r1, #8]
        str  r0, [r1, #0xc]
        movs r0, #0xa1
        strb r0, [r1, #0]
        movs r0, #{SUBTYPE}
        strb r0, [r1, #1]
        strh r4, [r1, #2]
        mov  r0, r1
        movs r1, #0xf
        bl   #{hex(CKSUM_FN)}
        mov  r1, sp
        strb r0, [r1, #0xf]
        mov  r0, sp
        bl   #{hex(SEND_FN)}
        add  sp, #0x10
        mov  r5, r4
        movs r2, #0x18
        pop  {{r4, pc}}
    """


def main():
    inp, outp = sys.argv[1], sys.argv[2]
    d = bytearray(open(inp, "rb").read())
    orig_size = len(d)
    print(f"input {inp}  size {orig_size} (0x{orig_size:x})  EOF VMA 0x{BASE+orig_size:08x}")

    got = sha_over(d).hex()
    stored = d[0x1c4:0x1e4].hex()
    print(f"stock recomputed SHA {got}\nstock stored     SHA {stored}")
    assert got == stored == STOCK_SHA, "stock SHA mismatch -> abort (wrong base image)"
    print("stock SHA OK\n")

    # sanity: the 4 bytes we displace must be `mov r5,r0`(0x4605) + `movs r2,#0x18`(0x2218)
    disp = bytes(d[v2f(HOOK_VMA):v2f(HOOK_VMA) + 4])
    print(f"displaced bytes @0x{HOOK_VMA:08x}: {disp.hex()} (expect 0546 1822 = mov r5,r0; movs r2,#0x18)")
    assert disp == bytes.fromhex("05461822"), "displaced insns mismatch -> abort (wrong hook site)"

    ks = Ks(KS_ARCH_ARM, KS_MODE_THUMB)
    cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    stub_vma = BASE + orig_size
    assert stub_vma % 4 == 0, f"stub base 0x{stub_vma:x} not 4-aligned"

    stub, _ = ks.asm(stub_asm(), stub_vma)
    stub = bytes(stub)
    print(f"stub @0x{stub_vma:08x}  {len(stub)} bytes")
    for i in cs.disasm(stub, stub_vma):
        print(f"   {i.address:08x}  {i.mnemonic:6} {i.op_str}")

    hook, _ = ks.asm(f"bl #{hex(stub_vma)}", HOOK_VMA)
    hook = bytes(hook)
    assert len(hook) == 4, f"hook not 4 bytes: {hook.hex()}"
    print(f"\nhook @0x{HOOK_VMA:08x}: {hook.hex()}")
    for i in cs.disasm(hook, HOOK_VMA):
        print(f"   {i.address:08x}  {i.mnemonic:6} {i.op_str}")

    d[v2f(HOOK_VMA):v2f(HOOK_VMA) + 4] = hook
    d += stub
    new_size = len(d)

    struct.pack_into("<I", d, 0x58, new_size - 0x450)
    d[0x52] &= ~0x80
    new_sha = sha_over(d)
    d[0x1c4:0x1e4] = new_sha
    struct.pack_into("<I", d, 0x0c, body_sum(d))

    assert sha_over(d).hex() == d[0x1c4:0x1e4].hex(), "SHA self-check FAILED"
    assert struct.unpack_from("<I", d, 0x0c)[0] == body_sum(d), "body-sum self-check FAILED"
    assert struct.unpack_from("<I", d, 0x58)[0] == new_size - 0x450, "payload_len FAILED"
    print(f"\nnew size {new_size} (0x{new_size:x})  grew {new_size-orig_size} B")
    print(f"new SHA @0x1c4 = {new_sha.hex()}")
    print(f"body-sum @0x0c = 0x{body_sum(d):08x}")
    open(outp, "wb").write(d)
    print(f"\nwrote {outp}")


if __name__ == "__main__":
    main()
