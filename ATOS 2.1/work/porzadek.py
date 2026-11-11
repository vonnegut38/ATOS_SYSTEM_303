# Porzadek w repo: kopie *.przed-* i jednorazowe skrypty -> ../ARCHIWUM_ATOS21 (poza repo; nic nie jest usuwane)
import os, re, shutil, subprocess, glob
P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; ARCH="/Users/xxx/Documents/Deepseek_test/ARCHIWUM_ATOS21"
tracked=set(subprocess.run(["git","ls-files"],cwd=P,capture_output=True,text=True).stdout.splitlines())
moved=[];untrack=[]
def move(rel,sub):
    src=os.path.join(P,rel); dst=os.path.join(ARCH,sub,rel)
    os.makedirs(os.path.dirname(dst),exist_ok=True)
    if os.path.exists(dst): dst=dst+".dup"
    if rel in tracked: untrack.append(rel)
    shutil.move(src,dst); moved.append(rel)
for root,dirs,files in os.walk(P):
    if "/.git" in root: continue
    for f in files:
        if re.search(r"\.przed-",f):
            move(os.path.relpath(os.path.join(root,f),P),"kopie-przed")
pat=["gitc*.py","updimg*.py","boot_world*.py","dblprof*.py","mkprof*.py","mvtest*.py","world_probe*.py","dbg_tostask*.py","restore_*.py"]
for pt in pat:
    for f in glob.glob(os.path.join(P,"work",pt)):
        move(os.path.relpath(f,P),"work-skrypty")
if untrack:
    r=subprocess.run(["git","rm","--cached","-q","--"]+untrack,cwd=P,capture_output=True,text=True); print("untracked",len(untrack),r.stderr[-300:])
open(os.path.join(ARCH,"CZYTAJ.TXT"),"w").write("Przeniesione z repozytorium ATOS 2.1 (2026-11-11): kopie zapasowe *.przed-* (kopie-przed/) i\njednorazowe skrypty z work/ (work-skrypty/).  Sciezki jak w repo.  Nic nie zostalo usuniete.\n")
print("przeniesiono",len(moved))
