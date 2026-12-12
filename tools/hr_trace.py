import os
os.environ.setdefault("GHIDRA_INSTALL_DIR","~/tools/ghidra_12.1.4_PUBLIC")
import pyghidra; pyghidra.start(verbose=False)
from ghidra.base.project import GhidraProject
proj=GhidraProject.openProject("~/tools","r09proj",True)
program=proj.openProgram("/","r09.bin",True)
fm=program.getFunctionManager(); listing=program.getListing(); rm=program.getReferenceManager()
af=program.getAddressFactory()
def A(v): return af.getDefaultAddressSpace().getAddress(v)
def fn(a):
    f=fm.getFunctionContaining(a); return "%s@%x"%(f.getName(),f.getEntryPoint().getOffset()) if f else str(a)
# 1) disasm the 3 health-value readers to find the SRAM struct + offsets
for ep in (0x832b66,0x832b6e,0x832bdc):
    f=fm.getFunctionContaining(A(ep)); print("\n==== %s ===="%fn(A(ep)))
    it=listing.getInstructions(f.getBody(),True); n=0
    while it.hasNext() and n<20:
        ins=it.next(); n+=1
        rs=" ".join("%s->%s"%(r.getReferenceType(),r.getToAddress()) for r in ins.getReferencesFrom())
        print("  %s %-24s %s"%(ins.getAddress(),ins,rs))
# 2) DAT_00832c0c pointer value + who references that SRAM struct's HR/health fields
import struct
data=open("~/tools/r09.bin","rb").read(); base=0x824cac
ptr=struct.unpack_from("<I",data,0x832c0c-base)[0]
print("\n*(0x832c0c) = 0x%08x (health struct SRAM base?)"%ptr)
for off in (0x54,0x8c,0x0,0x4):
    tgt=ptr+off
    try:
        refs=list(rm.getReferencesTo(A(tgt)))
    except Exception as e:
        refs=[]
    print(" refs to 0x%08x (+0x%x): %s"%(tgt,off, ", ".join(sorted(set("%s %s"%(fn(r.getFromAddress()),r.getReferenceType()) for r in refs)))[:300] or "none"))
