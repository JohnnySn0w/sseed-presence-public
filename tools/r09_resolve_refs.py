#!/usr/bin/env python3
"""Resolve base+offset string references via Ghidra's SymbolicPropogator, then
report which functions reference the biosignal strings. Read-only: propagation is
in-memory on the opened program; we do NOT save the project."""
import os
os.environ.setdefault("GHIDRA_INSTALL_DIR", "~/tools/ghidra_12.1.4_PUBLIC")
import pyghidra
pyghidra.start(verbose=False)

from ghidra.base.project import GhidraProject
from ghidra.program.util import SymbolicPropogator
from ghidra.app.plugin.core.analysis import ConstantPropagationContextEvaluator
from ghidra.util.task import ConsoleTaskMonitor

proj = GhidraProject.openProject("~/tools", "r09proj", True)
program = proj.openProgram("/", "r09.bin", True)
monitor = ConsoleTaskMonitor()
fm = program.getFunctionManager()

# Targets: (name, vma). We'll accept a resolved value landing within +/-64 of the
# string start as a hit (base is often a rounded value + small add).
TARGETS = [
    ("vc30fx_sc", 0x8452e0),
    ("VC_HRV_RMSSD", 0x8461a0),
    ("spo2_VC30F", 0x8464c4),
    ("m_heart_rate_timer_id", 0x8294bc),
    ("hr_module.c", 0x832c20),
    ("lis3dh_spi.c", 0x831f60),
    ("gsensor_read_timer_id", 0x831f24),
]

# hits[target_name] -> set of function names
hits = {t[0]: {} for t in TARGETS}

def classify(v):
    for name, base in TARGETS:
        if base <= v < base + 0x60:
            return name
    return None

total = fm.getFunctionCount()
n = 0
for func in fm.getFunctions(True):
    n += 1
    ep = func.getEntryPoint()
    try:
        sp = SymbolicPropogator(program)
        ev = ConstantPropagationContextEvaluator(monitor, True)  # trustWriteMemOnRead
        sp.flowConstants(ep, func.getBody(), ev, False, monitor)
    except Exception as e:
        continue
    # walk instructions, read resolved register constants, classify
    listing = program.getListing()
    it = listing.getInstructions(func.getBody(), True)
    while it.hasNext():
        ins = it.next()
        a = ins.getAddress()
        for r in ins.getResultObjects() if hasattr(ins, "getResultObjects") else []:
            pass
        # check every register operand's propagated value at this instruction
        for opidx in range(ins.getNumOperands()):
            for obj in ins.getOpObjects(opidx):
                cls = obj.getClass().getSimpleName()
                if cls == "Register":
                    val = sp.getRegisterValue(a, obj)
                    if val is not None and not val.isRegisterRelativeValue():
                        v = val.getValue() & 0xFFFFFFFF
                        c = classify(v)
                        if c:
                            hits[c][func.getName()] = "0x%08x@%s" % (v, a)
    if n % 100 == 0:
        print("scanned %d/%d" % (n, total), flush=True)

print("\n\n########## RESOLVED biosignal string references ##########")
for name, base in TARGETS:
    fns = hits[name]
    print("\n=== %-24s 0x%08x : %d referencing fn(s)" % (name, base, len(fns)))
    for fn, where in sorted(fns.items()):
        print("   %s  (%s)" % (fn, where))
