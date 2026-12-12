#!/usr/bin/env python3
"""Standalone PyGhidra decompile of the saved R09 project.

Runs as a normal Python process via JPype -> avoids the headless GhidraScript
paths that are both walled on this box (.java = OSGi compile hang, .py = "not
started with PyGhidra"). Reuses the analyzed, base-set (0x824cac) r09proj
read-only and dumps full C for every function so the VC30F/HR producer and the
A1/A103 emit path can be grepped offline.
"""
import os
import sys

os.environ.setdefault("GHIDRA_INSTALL_DIR", "~/tools/ghidra_12.1.4_PUBLIC")

import pyghidra
pyghidra.start(verbose=False)

from ghidra.base.project import GhidraProject
from ghidra.app.decompiler import DecompInterface, DecompileOptions
from ghidra.util.task import ConsoleTaskMonitor

OUT = "~/tools/r09_decomp.c"
IDX = "~/tools/r09_funcs.txt"

proj = GhidraProject.openProject("~/tools", "r09proj", True)
program = proj.openProgram("/", "r09.bin", True)  # readOnly
print("opened program:", program.getName(), "base:", program.getImageBase(), flush=True)

fm = program.getFunctionManager()
rm = program.getReferenceManager()
total = fm.getFunctionCount()
print("functions:", total, flush=True)

di = DecompInterface()
di.setOptions(DecompileOptions())
di.toggleCCode(True)
print("decompiler openProgram:", di.openProgram(program), flush=True)

monitor = ConsoleTaskMonitor()
out = open(OUT, "w")
idx = open(IDX, "w")
out.write("// R09 decompile base=%s functions=%d\n" % (program.getImageBase(), total))
idx.write("# name\tentry\tcallers\n")

n = ok = 0
for f in fm.getFunctions(True):
    n += 1
    ep = f.getEntryPoint()
    callers = set()
    for r in rm.getReferencesTo(ep):
        c = fm.getFunctionContaining(r.getFromAddress())
        if c is not None:
            callers.add(c.getName())
    cstr = " ".join(sorted(callers))
    idx.write("%s\t%s\t%s\n" % (f.getName(), ep, cstr))
    out.write("\n// ================================================================\n")
    out.write("// FUNC %s @ %s  callers: %s\n" % (f.getName(), ep, cstr))
    out.write("// ================================================================\n")
    res = di.decompileFunction(f, 30, monitor)
    if res is not None and res.decompileCompleted():
        out.write(res.getDecompiledFunction().getC())
        ok += 1
    else:
        out.write("// <decompile failed: %s>\n" % (res.getErrorMessage() if res else "null"))
    out.flush()
    if n % 25 == 0:
        print("progress %d/%d (ok=%d)" % (n, total, ok), flush=True)

out.close()
idx.close()
di.dispose()
print("DONE %d/%d -> %s" % (ok, n, OUT), flush=True)
try:
    proj.close()
except Exception:
    pass
