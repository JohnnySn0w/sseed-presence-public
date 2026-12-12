#!/usr/bin/env python3
"""R09 raw-PPG CFW patch builder -- REALTIME-HR variant (T-3973 follow-on).

WHY a new patch (vs r09_build_rawppg.py):
  The original hook sits in FUN_00835bd6 (reached via FUN_00833de0), which only
  runs on the ECG / spot-measurement tick. This PPG-only ring (supportEcg=false)
  never runs that path, so the original a1-06 emit never fires. The REALTIME-HR
  handler FUN_00826aaa DOES run every report cycle (proven worn), sends a1-01/02/
  03/05 unconditionally, and the live optical sample is in SRAM at 0x209ccc
  (pointer literal at 0x826fe4). We piggy-back a1-06 on the proven a1-01 egress.

HOOK: replace the a1-01 send `bl 0x82c8ac` @VMA 0x826b04 (in FUN_00826aaa) with
  `bl <stub>`. On entry r0 = &a1-01 packet (set by `add r0,sp,#4` @0x826b02).
  The stub:
    1. performs the DISPLACED a1-01 send first (bl 0x82c8ac, r0 still valid),
       so a1-01's timing/bytes are identical to stock;
    2. builds a 16-byte `A1 06 <ch0 u16 LE> <ch1 u16 LE> 00x9 <cksum>` where
       ch0/ch1 are the low 16 bits of the two optical channels read live from
       *(0x826fe4)=0x209ccc  (+0, +4);
    3. checksums via FUN_00828b94(buf,15), sends via FUN_0082c8ac;
    4. returns to 0x826b08 via pop {..,pc} (LR from the `bl <stub>`).
  All callee-saved regs (r4-r7) are push/pop preserved, so behaviour across the
  call is identical to the original `bl 0x82c8ac` (which also preserves r4-r7).

  Cortex-M0 / ARMv6-M core (no movw/movt/IT anywhere in the image) => the buffer
  pointer is built with Thumb-1 movs/lsls/adds only, then dereferenced.

Rebuild per the cracked-SHA recipe (2026-09-22 note). OFFLINE-VERIFIED.
FLASH REMAINS RESERVED (recovery net + explicit go). This script NEVER flashes.
"""
import sys, os, struct, hashlib
sys.path.insert(0, os.path.expanduser("~/kslib"))  # keystone/capstone live here
from keystone import Ks, KS_ARCH_ARM, KS_MODE_THUMB
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

BASE      = 0x824cac
HOOK_VMA  = 0x826b04          # the a1-01 send `bl 0x82c8ac` to displace
DISP_TGT  = 0x82c8ac          # displaced instruction target (a1-01 send), preserved
RET_VMA   = 0x826b08          # instruction after the hooked bl (implicit pop-return target)
CKSUM_FN  = 0x828b94          # FUN_00828b94(buf,len) -> uxtb sum
SEND_FN   = 0x82c8ac          # FUN_0082c8ac(&pkt16) A1 TX enqueue
PTR_LIT   = 0x826fe4          # literal holding &raw_sample_buf (= *0x826fe4 = 0x209ccc)
SUBTYPE   = 0x06              # a1 subtype (01/02/03/05 in use by FUN_00826aaa)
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

def main():
    inp, outp = sys.argv[1], sys.argv[2]
    d = bytearray(open(inp, "rb").read())
    stock = bytes(d)                      # keep a copy for the untouched-path diff
    orig_size = len(d)
    print(f"input {inp}  size {orig_size} (0x{orig_size:x})  EOF VMA 0x{BASE+orig_size:08x}")

    # 0) sanity: stock SHA must reproduce (validates seg math on THIS file)
    got = sha_over(d).hex()
    stored = d[0x1c4:0x1e4].hex()
    print(f"stock recomputed SHA {got}\nstock stored     SHA {stored}")
    assert got == stored == STOCK_SHA, "stock SHA mismatch -> abort (seg math wrong for this build)"
    print("[check a] stock SHA OK\n")

    # 0b) sanity: hook site holds the expected stock instruction
    assert d[v2f(HOOK_VMA):v2f(HOOK_VMA)+4].hex() == HOOK_ORIG, \
        f"hook site not stock: {d[v2f(HOOK_VMA):v2f(HOOK_VMA)+4].hex()}"
    print(f"hook site 0x{HOOK_VMA:08x} stock bytes {HOOK_ORIG} (bl 0x{DISP_TGT:x}) OK\n")

    ks = Ks(KS_ARCH_ARM, KS_MODE_THUMB)
    cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    stub_vma = BASE + orig_size          # append at EOF
    assert stub_vma % 4 == 0, f"stub base 0x{stub_vma:x} not 4-aligned"

    # ---- stub assembly ----
    # push{r4-r7,lr} preserves callee-saved regs the caller relies on across the
    # send (r7=HR struct, used @0x826b0e). Displaced a1-01 send goes FIRST because
    # it consumes r0 (=&a1-01 pkt) from entry; then we build+send a1-06.
    # buffer @sp: A1 06 ch0(LE) ch1(LE) 00x9 cksum.  ptr built Thumb-1-only.
    stub_asm = f"""
        push {{r4,r5,r6,r7,lr}}
        bl   #{hex(DISP_TGT)}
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
        movs r5, #0x82
        lsls r5, r5, #8
        adds r5, #0x6f
        lsls r5, r5, #8
        adds r5, #0xe4
        ldr  r5, [r5, #0]
        ldrh r0, [r5, #0]
        strh r0, [r4, #2]
        ldrh r0, [r5, #4]
        strh r0, [r4, #4]
        mov  r0, r4
        movs r1, #0xf
        bl   #{hex(CKSUM_FN)}
        strb r0, [r4, #0xf]
        mov  r0, r4
        bl   #{hex(SEND_FN)}
        add  sp, #0x10
        pop  {{r4,r5,r6,r7,pc}}
    """
    stub, _ = ks.asm(stub_asm, stub_vma)
    stub = bytes(stub)
    print(f"stub @0x{stub_vma:08x}  {len(stub)} bytes  ({stub.hex()})")
    for i in cs.disasm(stub, stub_vma):
        print(f"   {i.address:08x}  {i.mnemonic:6} {i.op_str}")

    # ---- hook: bl <stub> at HOOK_VMA ----
    hook, _ = ks.asm(f"bl #{hex(stub_vma)}", HOOK_VMA)
    hook = bytes(hook)
    assert len(hook) == 4, f"hook not 4 bytes: {hook.hex()}"
    print(f"\nhook @0x{HOOK_VMA:08x}: {HOOK_ORIG} -> {hook.hex()}")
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
    sha_ok  = sha_over(d).hex() == d[0x1c4:0x1e4].hex()
    bsum_ok = struct.unpack_from("<I", d, 0x0c)[0] == body_sum(d)
    plen_ok = struct.unpack_from("<I", d, 0x58)[0] == new_size - 0x450
    assert sha_ok,  "SHA self-check FAILED"
    assert bsum_ok, "body-sum self-check FAILED"
    assert plen_ok, "payload_len FAILED"
    print(f"\nnew size {new_size} (0x{new_size:x})  grew {new_size-orig_size} B")
    print(f"[check c] payload_len @0x58 = 0x{new_size-0x450:x}  (self-check OK)")
    print(f"not_ready @0x52 = 0x{d[0x52]:02x} (bit7 cleared)")
    print(f"[check b] new SHA @0x1c4 = {new_sha.hex()}  (self-check OK)")
    print(f"[check c2] body-sum @0x0c = 0x{body_sum(d):08x}  (self-check OK)")

    # ---- untouched-path proof: within [0,orig_size) only the 4 hook bytes +
    #      the 4 header fields (0x0c body-sum, 0x1c4 SHA, 0x52 flag, 0x58 plen)
    #      may differ from stock.  Everything else -- incl. the a1-01 build code
    #      0x826aae..0x826b02 and every other a1-xx send -- is byte-identical.
    HDR = set(range(0x0c,0x10)) | set(range(0x1c4,0x1e4)) | {0x52} | set(range(0x58,0x5c))
    HOOKB = set(range(v2f(HOOK_VMA), v2f(HOOK_VMA)+4))
    diffs = [i for i in range(orig_size) if d[i] != stock[i]]
    unexpected = [i for i in diffs if i not in HDR and i not in HOOKB]
    print(f"\n[check e] bytes changed in [0,orig_size): {len(diffs)} "
          f"(hook=4, header={len(HDR)} slots); unexpected={len(unexpected)}")
    assert not unexpected, f"UNEXPECTED byte changes in stock region: {[hex(x) for x in unexpected]}"
    # a1-01 build block (0x826aae..0x826b02) explicitly identical
    a0, a1 = v2f(0x826aae), v2f(0x826b02)
    assert d[a0:a1] == stock[a0:a1], "a1-01 build block changed!"
    print("[check e] a1-01 build+egress path (0x826aae..0x826b02) byte-identical; "
          "only hook bl @0x826b04 rewritten")

    open(outp, "wb").write(d)
    print(f"\nwrote {outp}  ({new_size} bytes)")

    # ---- show the patched hook site + a1-01 block from the NEW image ----
    print("\n--- patched image: FUN_00826aaa a1-01 block 0x826af6..0x826b0c ---")
    s, e = v2f(0x826af6), v2f(0x826b0c)
    for i in cs.disasm(bytes(d[s:e]), 0x826af6):
        print(f"   {i.address:08x}  {i.mnemonic:6} {i.op_str}")

if __name__ == "__main__":
    main()
