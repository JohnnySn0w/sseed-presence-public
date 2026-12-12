import os,struct
os.environ.setdefault("GHIDRA_INSTALL_DIR","~/tools/ghidra_12.1.4_PUBLIC")
import pyghidra; pyghidra.start(verbose=False)
from ghidra.base.project import GhidraProject
proj=GhidraProject.openProject("~/tools","r09proj",True)
program=proj.openProgram("/","r09.bin",True)
fm=program.getFunctionManager(); rm=program.getReferenceManager(); af=program.getAddressFactory()
def A(v): return af.getDefaultAddressSpace().getAddress(v)
def fn(a):
    f=fm.getFunctionContaining(a); return "%s@%x"%(f.getName(),f.getEntryPoint().getOffset()) if f else "?"
data=open("~/tools/r09.bin","rb").read(); base=0x824cac
# flash words that are SRAM pointers into the sensor/health range 0x20b000-0x20d000
seen={}
for off in range(0,len(data)-3,4):
    w=struct.unpack_from("<I",data,off)[0]
    if 0x0020b000<=w<0x0020d000:
        flashaddr=base+off
        # who references this flash literal (loads the pointer)?
        try: refs=list(rm.getReferencesTo(A(flashaddr)))
        except: refs=[]
        for r in refs:
            key=fn(r.getFromAddress())
            seen.setdefault(key,set()).add(w)
for f,ws in sorted(seen.items()):
    print("%-24s ctx-ptrs: %s"%(f, " ".join("0x%06x"%w for w in sorted(ws))))
