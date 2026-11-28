# Compatibility harness, part 1 (Mac): each program on a reference STE
# (Hatari STE, 68030, EmuTOS 256 ROM) and in the ATOS exclusive mode.
# Raw results to work/compat/<NAME>/ ; part 2 (compat_report.py) compares.
import subprocess, os, time, shutil, json, re, sys
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; P=D+"/ATOS 2.1"; W=P+"/work"; C=W+"/dl_ste/cc"
H=D+"/atari-030-port/hatari-src/build-card/src/hatari"
OUT=W+"/compat"; os.makedirs(OUT, exist_ok=True)
PROGS=[("BOINGSTE","boingste","BOINGSTE.PRG"),("TECHNO","techno","TEKNO.PRG"),("UTOPOS","utopos","UTOPOS.PRG"),
       ("JUNGLE","jungle","BOOT.PRG"),("DYNAMITE","dynamite","DYNAMITE.TOS"),("ELECTRO","electro","ELECTRO.PRG"),("SUNNY","sunny","SUNNY.PRG")]
extra_list=W+"/.compatprogs"           # optional: "NAME dir PRG" lines (folders under dl_ste/cc)
if os.path.exists(extra_list):
    for l in open(extra_list):
        p=l.split()
        if len(p)==3: PROGS.append(tuple(p))
only=open(W+"/.compatonly").read().split() if os.path.exists(W+"/.compatonly") else []
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
ACSI=sum([["--acsi","%d=none"%i] for i in range(8)],[])

def fifo_open(path):
    for _ in range(200):
        if os.path.exists(path): break
        time.sleep(0.05)
    return open(path,"w")

def reference(name,d,prg,o):
    fifo="/tmp/cmp_ref.fifo"
    if os.path.exists(fifo): os.unlink(fifo)
    open("/tmp/cmp_empty.cfg","w").write("")
    args=[H,"-c","/tmp/cmp_empty.cfg","--machine","ste","--cpulevel","3","--tos",D+"/work/emutos-build/etos256us.img","--memsize","4",
          "--monitor","rgb","--harddrive",C+"/"+d,"--auto","C:\\"+prg,"--sound","off","--statusbar","false","--confirm-quit","false",
          "--fast-forward","off","--debug-except","none","--cmd-fifo",fifo]+ACSI+["--ide-master","none"]
    p=subprocess.Popen(args,stdout=open(o+"/ref.out","w"),stderr=subprocess.STDOUT,env=env)
    w=fifo_open(fifo)
    for t,n in [(20,"a"),(15,"b"),(15,"c")]:
        time.sleep(t); w.write("hatari-debug screenshot /tmp/cmp-ref-%s.png\n"%n); w.flush()
    time.sleep(1.5); p.kill(); p.wait()
    for n in "abc":
        if os.path.exists("/tmp/cmp-ref-%s.png"%n): shutil.move("/tmp/cmp-ref-%s.png"%n,o+"/ref_%s.png"%n)

def atos(name,d,prg,o,offs):
    img="/tmp/cmp_atos.img"
    if os.path.exists(img): os.unlink(img)
    subprocess.run(["cp","-c",A+"/ATOS.img",img],check=True)
    wr=o+"/wrun"; os.makedirs(wr,exist_ok=True)
    open(wr+"/WORLD.RUN","w").write("\\GAMES\\%s\\%s"%(name,prg))
    for a,b in (("\\GAMES\\"+name,C+"/"+d),("\\SYSTEM",W+"/sttos_test")):
        subprocess.run(["python3",P+"/tools/install_tree.py",img,a,b],capture_output=True)
    subprocess.run(["python3",P+"/tools/install_boot_sys.py",img,wr+"/WORLD.RUN","--data"],capture_output=True)
    subprocess.run(["python3",P+"/tools/install_boot_sys.py",img,P+"/build/system/KERNEL.SYS"],capture_output=True)
    fifo="/tmp/cmp_atos.fifo"
    if os.path.exists(fifo): os.unlink(fifo)
    args=[H,"-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram","64",
          "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off",
          "--fast-forward","off","--tos",A+"/BIOS.bin","--patch-tos","false","--statusbar","false","--borders","false","--sound","44100",
          "--natfeats","on","--confirm-quit","false","--atos030","on","--ide-master",img]+ACSI+["--cmd-fifo",fifo]
    outf=o+"/atos.out"
    p=subprocess.Popen(args,stdout=open(outf,"w"),stderr=subprocess.STDOUT,env=env)
    w=fifo_open(fifo)
    def c(s,dl=0.6): w.write("hatari-debug "+s+"\n"); w.flush(); time.sleep(dl)
    def dump(tag):
        c("m $03f08000 128",1.0)
        txt=open(outf,errors="replace").read()
        m=re.findall(r"^03F08000: (?:[0-9a-f]{2} ){8}([0-9a-f]{2}) ([0-9a-f]{2}) ([0-9a-f]{2}) ([0-9a-f]{2})",txt,re.M)
        if not m: return
        st=int("".join(m[-1]),16)
        if not (0x01000000<=st<0x05000000): return
        c("m $%x 4"%(st+offs["frames"])); c("m $%x 4"%(st+offs["prog_frames"])); c("m $%x 4"%(st+offs["flips"]))
        c("m $%x %d"%(st+offs["log_magic"],offs["log_len"]),1.5)
        c("r",0.8)
        open(o+"/atos_dump_%s.txt"%tag,"w").write("STATE %08x\n"%st)
    for t,n in [(70,"a"),(20,"b"),(20,"c")]:
        time.sleep(t); c("screenshot /tmp/cmp-atos-%s.png"%n,1.0); dump(n)
    time.sleep(1); p.kill(); p.wait()
    for n in "abc":
        if os.path.exists("/tmp/cmp-atos-%s.png"%n): shutil.move("/tmp/cmp-atos-%s.png"%n,o+"/atos_%s.png"%n)

offs=json.load(open(W+"/compat_offs.json"))
for name,d,prg in PROGS:
    if only and name not in only: continue
    o=OUT+"/"+name; t=time.time()
    # .compatnoref: keep the last reference run (it does not depend on ATOS)
    keep=os.path.exists(W+"/.compatnoref") and os.path.exists(o+"/ref_c.png")
    if keep:
        for f in os.listdir(o):
            if not f.startswith("ref"): os.unlink(o+"/"+f) if os.path.isfile(o+"/"+f) else shutil.rmtree(o+"/"+f)
    else:
        shutil.rmtree(o,ignore_errors=True); os.makedirs(o)
        try: reference(name,d,prg,o)
        except Exception as e: open(o+"/ref_error.txt","w").write(repr(e))
    try: atos(name,d,prg,o,offs)
    except Exception as e: open(o+"/atos_error.txt","w").write(repr(e))
    print(name,int(time.time()-t),"s",flush=True)
json.dump({"progs":[p[0] for p in PROGS if not only or p[0] in only],"offs":offs,"time":time.strftime("%Y-%m-%d %H:%M")},open(OUT+"/run.json","w"))
