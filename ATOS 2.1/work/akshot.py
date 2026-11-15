import subprocess, os, time, shutil, json, re
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; R=D+"/OBRAZY_ATOS_2.1-beta2"; P=D+"/ATOS 2.1"; W=P+"/work"
st=json.load(open(W+"/.sisteps.json"))
img="/tmp/si.img"
if os.path.exists(W+"/brk.ini"): shutil.copy(W+"/brk.ini","/tmp/sis-brk.ini")
if os.path.exists(img): os.unlink(img)
ak=json.load(open(W+"/.akopts.json")) if os.path.exists(W+"/.akopts.json") else {}
subprocess.run(["cp","-c",ak.get("img",A+"/ATOS.img"),img],check=True)
if ak.get("apps"):
    import tempfile; td=tempfile.mkdtemp()
    for a in ak["apps"]: shutil.copy(P+"/build/system/"+a,td)
    print(subprocess.run(["python3",P+"/tools/install_tree.py",img,"\\SYSTEM\\APP",td],capture_output=True,text=True).stdout)
for imgdir,hostdir in ak.get("tree",[]):
    print(subprocess.run(["python3",P+"/tools/install_tree.py",img,imgdir,hostdir],capture_output=True,text=True).stdout[-200:])
for f in ak.get("sysdata",[]):
    print(subprocess.run(["python3",P+"/tools/install_boot_sys.py",img,f,"--data"],capture_output=True,text=True).stdout[-200:])
kp=ak.get("kernel",1)
if kp: print(subprocess.run(["python3",P+"/tools/install_boot_sys.py",img,kp if isinstance(kp,str) else P+"/build/system/KERNEL.SYS"],capture_output=True,text=True).stdout)
pass
pass
if False:
    print(subprocess.run(["python3",P+"/tools/install_tree.py",img,"\\SYSTEM",W+"/siextra"],capture_output=True,text=True).stdout)
sym={}
for l in subprocess.run(["/usr/local/bin/m68k-elf-nm",ak.get("elf",P+"/build/system/kernel.elf")],capture_output=True,text=True).stdout.splitlines():
    p=l.split()
    if len(p)==3: sym[p[2]]=int(p[0],16)
args=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram","64",
 "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off","--fast-forward","off",
 "--tos",ak.get("bios",A+"/BIOS.bin"),"--patch-tos","false","--statusbar","false","--borders","false","--sound","off","--natfeats","on",
 "--confirm-quit","false","--ide-master",img]+sum([["--acsi","%d=none"%i] for i in range(8)],[])
fifo="/tmp/si.fifo"
if os.path.exists(fifo): os.unlink(fifo)
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
out=W+"/sishots"; os.makedirs(out,exist_ok=True)
for f in os.listdir(out): os.unlink(os.path.join(out,f))
p=subprocess.Popen([ak.get("hatari",A+"/hatari")]+args+ak.get("extra",[])+["--cmd-fifo",fifo],stdout=open(out+"/hatari.out","w"),stderr=subprocess.STDOUT,env=env)
for _ in range(100):
    if os.path.exists(fifo): break
    time.sleep(0.05)
w=open(fifo,"w")
def c(s,d=0.12): w.write(s+"\n"); w.flush(); time.sleep(d)
seq=[0]
def ev(x,y,b):
    seq[0]=(seq[0]+1)&0xff; v=(x<<20)|(y<<10)|(b<<8)|seq[0]
    c("hatari-debug w $%x %s"%(sym["kdbg_test_mouse"]," ".join("$%02x"%q for q in v.to_bytes(4,"big"))),0.09)
time.sleep(1)
for s in st:
    if s[0]=="dbl": ev(s[1],s[2],0); time.sleep(0.3); ev(s[1],s[2],1); ev(s[1],s[2],0); ev(s[1],s[2],1); ev(s[1],s[2],0)
    elif s[0]=="clk": ev(s[1],s[2],0); time.sleep(0.3); ev(s[1],s[2],1); ev(s[1],s[2],0)
    elif s[0]=="sclk": ev(s[1],s[2],0); time.sleep(0.5); ev(s[1],s[2],1); time.sleep(0.4); ev(s[1],s[2],0)
    elif s[0]=="key": c("hatari-event keypress %s"%s[1],0.3)
    elif s[0]=="ev": c("hatari-event %s"%s[1],0.3)
    elif s[0]=="opt": c("hatari-option %s"%s[1],0.5)
    elif s[0]=="kd": c("hatari-event keydown %s"%s[1],0.3)
    elif s[0]=="ku": c("hatari-event keyup %s"%s[1],0.3)
    elif s[0]=="dbg": c("hatari-debug "+re.sub(r"\{(\w+)\}",lambda m:"$%x"%sym[m.group(1)],s[1]),0.5)
    elif s[0]=="sleep": time.sleep(s[1])
    elif s[0]=="r": c("hatari-debug r",0.4)
    elif s[0]=="shot": c("hatari-debug screenshot /tmp/sis-%s.png"%s[1],0.8)
if ak.get("keepimg"):
    c("hatari-shortcut quit",0.5)
    try: p.wait(timeout=15)
    except Exception: pass
p.kill(); p.wait()
if ak.get("keepimg"): subprocess.run(["cp","-c",img,W+"/si_last.img"])
os.unlink(img)
for f in os.listdir("/tmp"):
    if f.startswith("sis-"): shutil.move("/tmp/"+f,out+"/"+f[4:])
print(sorted(os.listdir(out)))
