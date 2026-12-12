#!/usr/bin/env python3
"""Query Ghidra's reference DB for xrefs to the biosignal strings, and also
run findBytes for the string-VMA pointer word, to pin the producer functions.
Runs in the already-set-up PyGhidra env against the saved r09proj (read-only)."""
import os
os.environ.setdefault("GHIDRA_INSTALL_DIR", "~/tools/ghidra_12.1.4_PUBLIC")
import pyghidra
pyghidra.start(verbose=False)

from ghidra.base.project import GhidraProject

proj = GhidraProject.openProject("~/tools", "r09proj", True)
program = proj.openProgram("/", "r09.bin", True)

fm = program.getFunctionManager()
rm = program.getReferenceManager()
af = program.getAddressFactory()
mem = program.getMemory()


def addr(v):
    return af.getDefaultAddressSpace().getAddress(v)


def fname(a):
    f = fm.getFunctionContaining(a)
    return ("%s@%s" % (f.getName(), f.getEntryPoint())) if f else "(no func) %s" % a


TARGETS = {
    "vc30fx_sc": 0x8452e0,
    "spo2_VC30F": 0x8464c4,
    "VC_HRV_RMSSD": 0x8461a0,
    "hr_module.c": 0x832c20,
    "lis3dh_spi.c": 0x831f60,
    "gsensor_read_timer_id": 0x831f24,
    "gsensor_shake_flag_timer_id": 0x831f40,
    "m_heart_rate_timer_id": 0x8294bc,
    "app_ring_sport_data_id": 0x828fac,
    "sports_mode_timer": 0x82f7b0,
}

for name, v in TARGETS.items():
    a = addr(v)
    refs = list(rm.getReferencesTo(a))
    print("\n=== %-28s 0x%08x : %d direct ref(s)" % (name, v, len(refs)))
    seen = set()
    for r in refs:
        fa = r.getFromAddress()
        fn = fname(fa)
        if fn not in seen:
            print("   <- %s  (from %s, %s)" % (fn, fa, r.getReferenceType()))
            seen.add(fn)

# Now scan MEMORY for the pointer word (Ghidra sees the loaded image incl. any
# regions the file layout maps) -> catch literal pools the file-only scan missed.
print("\n\n########## memory scan for pointer words ##########")
import jpype
for name, v in TARGETS.items():
    pat = bytes([v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, (v >> 24) & 0xFF])
    found = []
    a = mem.findBytes(program.getMinAddress(), jpype.JArray(jpype.JByte)(pat),
                      None, True, None)
    while a is not None and len(found) < 8:
        found.append(a)
        nxt = a.add(1)
        a = mem.findBytes(nxt, jpype.JArray(jpype.JByte)(pat), None, True, None)
    print("\n=== %-28s ptr-word 0x%08x : %d location(s)" % (name, v, len(found)))
    for loc in found:
        print("   litpool@%s  in %s" % (loc, fname(loc)))
