#!/usr/bin/env python3
"""Resolve base+offset string refs the RIGHT way: open a WRITABLE project copy,
run SymbolicPropogator with a reference-making evaluator INSIDE A TRANSACTION so
the computed references actually get created, then query getReferencesTo.
Works on r09proj_rw (a copy) so the original project is untouched."""
import os
os.environ.setdefault("GHIDRA_INSTALL_DIR", "~/tools/ghidra_12.1.4_PUBLIC")
import pyghidra
pyghidra.start(verbose=False)

from ghidra.base.project import GhidraProject
from ghidra.program.util import SymbolicPropogator
from ghidra.app.plugin.core.analysis import ConstantPropagationContextEvaluator
from ghidra.util.task import ConsoleTaskMonitor

proj = GhidraProject.openProject("~/tools", "r09proj_rw", True)
program = proj.openProgram("/", "r09.bin", False)  # WRITABLE
monitor = ConsoleTaskMonitor()
fm = program.getFunctionManager()
rm = program.getReferenceManager()
af = program.getAddressFactory()

def addr(v):
    return af.getDefaultAddressSpace().getAddress(v)

TARGETS = [
    ("vc30fx_sc", 0x8452e0), ("VC_HRV_RMSSD", 0x8461a0), ("spo2_VC30F", 0x8464c4),
    ("m_heart_rate_timer_id", 0x8294bc), ("hr_module.c", 0x832c20),
    ("lis3dh_spi.c", 0x831f60), ("gsensor_read_timer_id", 0x831f24),
    ("app_ring_sport_data_id", 0x828fac),
]

txid = program.startTransaction("resolve-refs")
made = 0
try:
    total = fm.getFunctionCount(); n = 0
    for func in fm.getFunctions(True):
        n += 1
        try:
            sp = SymbolicPropogator(program)
            ev = ConstantPropagationContextEvaluator(monitor, True)
            sp.flowConstants(func.getEntryPoint(), func.getBody(), ev, True, monitor)
        except Exception as e:
            continue
        if n % 100 == 0:
            print("propagated %d/%d" % (n, total), flush=True)
finally:
    program.endTransaction(txid, True)

print("\n########## references after propagation ##########")
for name, v in TARGETS:
    # check the string start and a small window (base+offset may target mid-string)
    fns = {}
    for delta in range(0, 0x40, 2):
        for r in rm.getReferencesTo(addr(v + delta)):
            fa = r.getFromAddress()
            fn = fm.getFunctionContaining(fa)
            key = ("%s@%s" % (fn.getName(), fn.getEntryPoint())) if fn else "(nofunc)"
            fns.setdefault(key, set()).add("+0x%x from %s" % (delta, fa))
    print("\n=== %-24s 0x%08x : %d referencing fn(s)" % (name, v, len(fns)))
    for fn, wheres in sorted(fns.items()):
        print("   %s  %s" % (fn, sorted(wheres)[0]))
