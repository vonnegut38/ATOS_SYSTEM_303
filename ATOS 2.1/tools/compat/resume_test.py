# Exclusive mode round trip: TECHNO starts, ESC ESC -> Y, back on the ATOS
# desktop without a reboot (the module's resume path).  Shots in compat/RESUME.
import subprocess, os, time, shutil
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; P=D+"/ATOS 2.1"; W=P+"/work"; C=W+"/dl_ste/cc"
H=D+"/atari-030-port/hatari-src/build-card/src/hatari"
o=W+"/compat/RESUME"; shutil.rmtree(o,ignore_errors=True); os.makedirs(o)
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
img="/tmp/cmp_res.img"
if os.path.exists(img): os.unlink(img)
subprocess.run(["cp","-c",A+"/ATOS.img",img],check=True)
os.makedirs(o+"/wrun",exist_ok=True)
EXIT=os.path.exists(W+"/.resexit")   # a program that ends by itself (Pterm0)
open(o+"/wrun/WORLD.RUN","w").write("\\GAMES\\EXIT\\EXIT.PRG" if EXIT else "\\GAMES\\TECHNO\\TEKNO.PRG")
OLD=os.path.exists(W+"/.resold")      # keep the installed kernel and \\SYSTEM
for a,b in ((("\\GAMES\\EXIT",W+"/exittest"),) if EXIT else (("\\GAMES\\TECHNO",C+"/techno"),)) + ((("\\SYSTEM",W+"/sttos_test"),) if not OLD else ()):
    subprocess.run(["python3",P+"/tools/install_tree.py",img,a,b],capture_output=True)
subprocess.run(["python3",P+"/tools/install_boot_sys.py",img,o+"/wrun/WORLD.RUN","--data"],capture_output=True)
if not OLD: subprocess.run(["python3",P+"/tools/install_boot_sys.py",img,P+"/build/system/KERNEL.SYS"],capture_output=True)
fifo="/tmp/cmp_res.fifo"
if os.path.exists(fifo): os.unlink(fifo)
ACSI=sum([["--acsi","%d=none"%i] for i in range(8)],[])
args=[H,"-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram","64",
      "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off",
      "--fast-forward","off","--tos",A+"/BIOS.bin","--patch-tos","false","--statusbar","false","--borders","false","--sound","44100",
      "--natfeats","on","--confirm-quit","false","--atos030","on","--ide-master",img]+ACSI+["--cmd-fifo",fifo]
p=subprocess.Popen(args,stdout=open(o+"/atos.out","w"),stderr=subprocess.STDOUT,env=env)
for _ in range(200):
    if os.path.exists(fifo): break
    time.sleep(0.05)
w=open(fifo,"w")
def c(s,dl=0.6): w.write(s+"\n"); w.flush(); time.sleep(dl)
time.sleep(70); c("hatari-debug screenshot /tmp/res1.png",1)
for k in ("1","1"): c("hatari-event keydown "+k,0.15); c("hatari-event keyup "+k,0.25)
time.sleep(3); c("hatari-debug screenshot /tmp/res2.png",1)
c("hatari-event keydown 21",0.15); c("hatari-event keyup 21",0.5)
time.sleep(15); c("hatari-debug screenshot /tmp/res3.png",1)
c("hatari-debug m $03f08000 16",1)
p.kill(); p.wait()
for i,n in ((1,'1_gra'),(2,'2_pytanie'),(3,'3_atos')):
    if os.path.exists('/tmp/res%d.png'%i): shutil.move('/tmp/res%d.png'%i,o+'/'+n+'.png')
print(open(o+"/atos.out",errors="replace").read()[-600:])
