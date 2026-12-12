#!/usr/bin/env python3
"""R09 combined raw-PPG + battery-mV CFW builder (T-3973, flash #2 image).

Applies BOTH hooks to the stock image in one pass and regenerates the integrity
fields once:
  - PPG     hook @0x835c06 -> stub A (a1 06 raw optical channels), from r09_build_rawppg
  - battery hook @0x827678 -> stub B (a1 07 raw vbat),              from r09_build_battery
Stub A is appended at the stock EOF (same VMA as r09_rawppg.bin, so the PPG half is
byte-identical to the flash-#1 image); stub B follows it, padded to 4-byte alignment.
The integrity regen (payload_len, not_ready bit, SHA @0x1c4, body-sum @0x0c) is the
same recipe both single-hook builders use.

Offline-verify each hook end-to-end with the emulators in hook-entry mode:
  r09_emulate_stub.py    r09_combined.bin hook
  r09_emulate_battery.py r09_combined.bin hook
FLASH REMAINS RESERVED (2nd R09 + the operator present + go; battery flash only after a
PPG-only flash proves stable, per).
"""
import sys, struct
from keystone import Ks, KS_ARCH_ARM, KS_MODE_THUMB
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

import r09_build_rawppg as PPG
import r09_build_battery as BAT

BASE = PPG.BASE
assert BAT.BASE == BASE and BAT.STOCK_SHA == PPG.STOCK_SHA


def v2f(v):
    return v - BASE


def main():
    inp, outp = sys.argv[1], sys.argv[2]
    d = bytearray(open(inp, "rb").read())
    orig_size = len(d)
    print(f"input {inp}  size {orig_size} (0x{orig_size:x})  EOF VMA 0x{BASE+orig_size:08x}")

    got = PPG.sha_over(d).hex()
    assert got == d[0x1c4:0x1e4].hex() == PPG.STOCK_SHA, "stock SHA mismatch -> abort (wrong base image)"
    print("stock SHA OK")
    disp = bytes(d[v2f(BAT.HOOK_VMA):v2f(BAT.HOOK_VMA) + 4])
    assert disp == bytes.fromhex("05461822"), f"battery hook site mismatch ({disp.hex()}) -> abort"

    ks = Ks(KS_ARCH_ARM, KS_MODE_THUMB)
    cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    hooks = {}
    for name, mod in (("ppg", PPG), ("battery", BAT)):
        pad = (-len(d)) % 4
        d += b"\x00" * pad
        stub_vma = BASE + len(d)
        assert stub_vma % 4 == 0
        stub = bytes(ks.asm(mod.stub_asm(), stub_vma)[0])
        hook = bytes(ks.asm(f"bl #{hex(stub_vma)}", mod.HOOK_VMA)[0])
        assert len(hook) == 4, f"{name} hook not 4 bytes: {hook.hex()}"
        d[v2f(mod.HOOK_VMA):v2f(mod.HOOK_VMA) + 4] = hook
        d += stub
        hooks[name] = stub_vma
        print(f"\n{name}: pad {pad}  stub @0x{stub_vma:08x} ({len(stub)} B)  hook @0x{mod.HOOK_VMA:08x} = {hook.hex()}")
        for i in cs.disasm(hook, mod.HOOK_VMA):
            print(f"   {i.address:08x}  {i.mnemonic:6} {i.op_str}")

    new_size = len(d)
    struct.pack_into("<I", d, 0x58, new_size - 0x450)
    d[0x52] &= ~0x80
    new_sha = PPG.sha_over(d)
    d[0x1c4:0x1e4] = new_sha
    struct.pack_into("<I", d, 0x0c, PPG.body_sum(d))

    assert PPG.sha_over(d).hex() == d[0x1c4:0x1e4].hex(), "SHA self-check FAILED"
    assert struct.unpack_from("<I", d, 0x0c)[0] == PPG.body_sum(d), "body-sum self-check FAILED"
    assert struct.unpack_from("<I", d, 0x58)[0] == new_size - 0x450, "payload_len FAILED"
    print(f"\nnew size {new_size} (0x{new_size:x})  grew {new_size-orig_size} B")
    print(f"new SHA @0x1c4 = {new_sha.hex()}")
    print(f"body-sum @0x0c = 0x{PPG.body_sum(d):08x}")
    open(outp, "wb").write(d)
    print(f"\nwrote {outp}  (ppg stub 0x{hooks['ppg']:08x}, battery stub 0x{hooks['battery']:08x})")


if __name__ == "__main__":
    main()
