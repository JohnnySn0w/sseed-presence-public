#!/usr/bin/env python3
"""R09 raw-PPG CFW patch builder (T-3973).

Hook: replace `bl 0x8339b2` @VMA 0x835c06 (in FUN_00835bd6, right after the raw
PPG read FUN_008362aa) with `bl <stub>`. The appended stub emits an `a1 06`
16-byte packet carrying the two raw 16-bit optical channels, then performs the
displaced `bl 0x8339b2` and returns to 0x835c0a with the timestamp in r0.

Rebuild per the cracked-SHA recipe (2026-09-22 note). Offline-verified.
FLASH REMAINS RESERVED (recovery net + explicit go).
"""
import sys, struct, hashlib
from keystone import Ks, KS_ARCH_ARM, KS_MODE_THUMB
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

BASE      = 0x824cac
HOOK_VMA  = 0x835c06          # the `bl 0x8339b2` to displace
DISP_TGT  = 0x8339b2          # FUN_008339b2 (t1 timestamp), preserved
RET_VMA   = 0x835c0a          # instruction after the hooked bl
CKSUM_FN  = 0x828b94          # FUN_00828b94(buf,len) -> uxtb sum
SEND_FN   = 0x82c8ac          # FUN_0082c8ac(&pkt16) A1 TX enqueue
SUBTYPE   = 0x06              # free A1 subtype (01/02/03/04/05 in use)
STOCK_SHA = "f91a0a0f78d5ce020727e517a426376c1036ff627db0ddfedce8534b302b8a54"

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

def stub_asm():
    """Stub source (absolute bl targets, so it assembles at any append VMA)."""
    # ---- stub assembly ----
    # push{r4-r7,lr}(0x14) + sub sp,#0x10 -> original [sp+0x28] is now [sp+0x4c]
    return f"""
        push {{r4,r5,r6,r7,lr}}
        sub  sp, #0x10
        mov  r4, sp
        movs r0, #0
        str  r0, [r4, #0]
        str  r0, [r4, #4]
        str  r0, [r4, #8]
        str  r0, [r4, #0xc]
        movs r0, #0xa1
        strb r0, [r4, #0]
        movs r0, #{SUBTYPE}
        strb r0, [r4, #1]
        ldrh r0, [r7]
        strh r0, [r4, #2]
        ldr  r1, [sp, #0x4c]
        ldrh r1, [r1]
        strh r1, [r4, #4]
        mov  r0, r4
        movs r1, #0xf
        bl   #{hex(CKSUM_FN)}
        strb r0, [r4, #0xf]
        mov  r0, r4
        bl   #{hex(SEND_FN)}
        add  sp, #0x10
        bl   #{hex(DISP_TGT)}
        pop  {{r4,r5,r6,r7,pc}}
    """


def main():
    inp, outp = sys.argv[1], sys.argv[2]
    d = bytearray(open(inp, "rb").read())
    orig_size = len(d)
    print(f"input {inp}  size {orig_size} (0x{orig_size:x})  EOF VMA 0x{BASE+orig_size:08x}")

    # 0) sanity: stock SHA must reproduce (validates seg math on THIS file)
    got = sha_over(d).hex()
    stored = d[0x1c4:0x1e4].hex()
    print(f"stock recomputed SHA {got}\nstock stored     SHA {stored}")
    assert got == stored == STOCK_SHA, "stock SHA mismatch -> abort (seg math wrong for this build)"
    print("stock SHA OK\n")

    ks = Ks(KS_ARCH_ARM, KS_MODE_THUMB)
    cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    stub_vma = BASE + orig_size          # append at EOF (4-aligned check below)
    assert stub_vma % 4 == 0, f"stub base 0x{stub_vma:x} not 4-aligned"

    stub, _ = ks.asm(stub_asm(), stub_vma)
    stub = bytes(stub)
    print(f"stub @0x{stub_vma:08x}  {len(stub)} bytes")
    for i in cs.disasm(stub, stub_vma):
        print(f"   {i.address:08x}  {i.mnemonic:6} {i.op_str}")

    # ---- hook: bl <stub> at HOOK_VMA ----
    hook, _ = ks.asm(f"bl #{hex(stub_vma)}", HOOK_VMA)
    hook = bytes(hook)
    assert len(hook) == 4, f"hook not 4 bytes: {hook.hex()}"
    print(f"\nhook @0x{HOOK_VMA:08x}: {hook.hex()}")
    for i in cs.disasm(hook, HOOK_VMA):
        print(f"   {i.address:08x}  {i.mnemonic:6} {i.op_str}")

    # ---- apply ----
    d[v2f(HOOK_VMA):v2f(HOOK_VMA)+4] = hook
    d += stub
    new_size = len(d)

    # payload_len @0x58 = filesize - 0x450
    struct.pack_into("<I", d, 0x58, new_size - 0x450)
    # not_ready bit: byte @0x52 clear bit7 (0x81 -> 0x01)
    d[0x52] &= ~0x80
    # regenerate SHA @0x1c4 (uses updated payload_len for seg3)
    new_sha = sha_over(d)
    d[0x1c4:0x1e4] = new_sha
    # body-sum @0x0c = sum32(0x50..EOF)  -- LAST (covers new SHA + payload)
    struct.pack_into("<I", d, 0x0c, body_sum(d))

    # ---- verify ----
    assert sha_over(d).hex() == d[0x1c4:0x1e4].hex(), "SHA self-check FAILED"
    assert struct.unpack_from("<I", d, 0x0c)[0] == body_sum(d), "body-sum self-check FAILED"
    assert struct.unpack_from("<I", d, 0x58)[0] == new_size - 0x450, "payload_len FAILED"
    print(f"\nnew size {new_size} (0x{new_size:x})  grew {new_size-orig_size} B")
    print(f"payload_len @0x58 = 0x{new_size-0x450:x}")
    print(f"not_ready @0x52 = 0x{d[0x52]:02x} (bit7 cleared)")
    print(f"new SHA @0x1c4 = {new_sha.hex()}  (self-check OK)")
    print(f"body-sum @0x0c = 0x{body_sum(d):08x}  (self-check OK)")

    open(outp, "wb").write(d)
    print(f"\nwrote {outp}")

if __name__ == "__main__":
    main()
