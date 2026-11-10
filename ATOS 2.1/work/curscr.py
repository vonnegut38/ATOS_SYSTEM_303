import subprocess, os, time, re, json
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; R=D+"/OBRAZY_ATOS_2.1-beta1"; P=D+"/ATOS 2.1"; W=P+"/work"
cfg=json.load(open(W+"/.curscr.json"))
img="/tmp/cs.img"
if os.path.exists(img): os.unlink(img)
subprocess.run(["cp","-c",R+"/ATOS21_beta1_IDE_ACSI.img",img],check=True)
sym={}
for l in subprocess.run(["/usr/local/bin/m68k-elf-nm",P+"/build/system/kernel.elf"],capture_output=True,text=True).stdout.splitlines():
    p=l.split()
    if len(p)==3: sym[p[2]]=int(p[0],16)
args=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram",str(cfg.get("ttram",64)),
 "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off","--fast-forward","off",
 "--tos",R+"/BIOS_ROM_E00000.bin","--patch-tos","false","--statusbar","false","--borders","false","--sound","off","--natfeats","on",
 "--confirm-quit","false","--ide-master",img]+sum([["--acsi","%d=none"%i] for i in range(8)],[])
fifo="/tmp/cs.fifo"
if os.path.exists(fifo): os.unlink(fifo)
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy",HATARI_CURTRACE=str(cfg.get("y",450)+6))
outf="/tmp/cs.out"; lo=open(outf,"w")
p=subprocess.Popen([A+"/hatari"]+args+["--cmd-fifo",fifo],stdout=lo,stderr=subprocess.STDOUT,env=env)
for _ in range(100):
    if os.path.exists(fifo): break
    time.sleep(0.05)
w=open(fifo,"w")
def c(s,d=0.0): w.write(s+"\n"); w.flush(); time.sleep(d)
seq=[0]
def ev(x,y,b):
    seq[0]=(seq[0]+1)&0xff; v=(x<<20)|(y<<10)|(b<<8)|seq[0]
    c("hatari-debug w $%x %s"%(sym["kdbg_test_mouse"]," ".join("$%02x"%q for q in v.to_bytes(4,"big"))),0.1)
time.sleep(40)
for o in cfg.get("open",[]):
    ev(o[0],o[1],0); time.sleep(0.3); ev(o[0],o[1],1); ev(o[0],o[1],0); ev(o[0],o[1],1); ev(o[0],o[1],0); time.sleep(3)
Y=cfg.get("y",450); ROW=Y+6; VR=0xC00000
ev(cfg.get("x0",60),Y-150,0); time.sleep(0.5)
c("hatari-debug echo BASE",0.3)
ev(cfg.get("x0",60),Y,0); time.sleep(0.5)
c("hatari-debug echo GO",0.05)
N=cfg.get("n",80); dx=cfg.get("dx",4); per=cfg.get("period",0.02)
t0=time.time()
for k in range(N):
    c("hatari-event mousemove %d 0"%dx)
    while time.time()-t0<(k+1)*per: time.sleep(0.002)
c("hatari-debug echo END",0.3)
time.sleep(1.5)
for nm in ("kdbg_acia_ovr_pc","kdbg_acia_bytes","kdbg_acia_overruns","ikbd_irq_dropped","ikbd_raw_head","ikbd_raw_tail","cursor_x","kdbg_ptr_polls","kdbg_ptr_moves"):
    if nm in sym: c("hatari-debug echo V %s"%nm,0.25); c("hatari-debug m $%x %d"%(sym[nm],32 if nm=="kdbg_acia_ovr_pc" else 4),0.35)
time.sleep(1); p.kill(); p.wait(); lo.close(); os.unlink(img)
import shutil; shutil.copy(outf,W+"/curscr.out")
od=W+"/curscr"; os.makedirs(od,exist_ok=True)
for f in os.listdir(od): os.unlink(os.path.join(od,f))
for f in os.listdir("/tmp"):
    if f.startswith("cs") and f.endswith(".png"): shutil.move("/tmp/"+f,od+"/"+f)
