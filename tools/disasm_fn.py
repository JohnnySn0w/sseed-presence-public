import os
os.environ.setdefault("GHIDRA_INSTALL_DIR","~/tools/ghidra_12.1.4_PUBLIC")
import pyghidra
pyghidra.start(verbose=False)
from ghidra.base.project import GhidraProject
proj=GhidraProject.openProject("~/tools","r09proj",True)
program=proj.openProgram("/","r09.bin",True)
fm=program.getFunctionManager(); listing=program.getListing()
af=program.getAddressFactory()
def addr(v): return af.getDefaultAddressSpace().getAddress(v)
for ep in (0x8329c2, 0x83199e):
    f=fm.getFunctionContaining(addr(ep))
    print("\n==== %s @ %x  body=%s ===="%(f.getName(),ep,f.getBody()))
    it=listing.getInstructions(f.getBody(),True)
    n=0
    while it.hasNext() and n<80:
        ins=it.next(); n+=1
        refs=ins.getReferencesFrom()
        rs=" ".join("%s->%s"%(r.getReferenceType(),r.getToAddress()) for r in refs)
        print("%s  %-28s %s"%(ins.getAddress(), ins, rs))
