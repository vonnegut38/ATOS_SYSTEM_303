# Boot the release image on a plain Mega ST + PAK68/3 030, 4 MB ST-RAM, no TT-RAM, ACSI.
import subprocess, os, time, shutil, sys
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; R=D+"/OBRAZY_ATOS_2.1-beta1"; P=D+"/ATOS 2.1"; W=P+"/work"
src=open(W+"/.stsrc").read().strip() if os.path.exists(W+"/.stsrc") else R+"/ATOS21_beta1_IDE_ACSI.img"
img="/tmp/st.img"
if os.path.exists(img): os.unlink(img)
subprocess.run(["cp","-c",src,img],check=True)
sym={}
for l in subprocess.run(["/usr/local/bin/m68k-elf-nm",P+"/build/system/kernel.elf"],capture_output=True,text=True).stdout.splitlines():
    p=l.split()
    if len(p)==3: sym[p[2]]=int(p[0],16)
rom=open(W+"/.strom").read().strip() if os.path.exists(W+"/.strom") else R+"/BIOS_ROM_E00000.bin"
args=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--ttram","0",
 "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off","--fast-forward","off",
 "--tos",rom,"--patch-tos","false","--statusbar","false","--borders","false","--sound","off","--natfeats","on",
 "--confirm-quit","false","--ide-master","none","--acsi","0="+img]+sum([["--acsi","%d=none"%i] for i in range(1,8)],[])
extra=open(W+"/.stextra").read().split() if os.path.exists(W+"/.stextra") else []
fifo="/tmp/st.fifo"
if os.path.exists(fifo): os.unlink(fifo)
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
out=W+"/stshots"; os.makedirs(out,exist_ok=True)
for f in os.listdir(out): os.unlink(os.path.join(out,f))
p=subprocess.Popen([A+"/hatari"]+args+extra+["--cmd-fifo",fifo],stdout=open(out+"/hatari.out","w"),stderr=subprocess.STDOUT,env=env)
for _ in range(100):
    if os.path.exists(fifo): break
    time.sleep(0.05)
w=open(fifo,"w")
def c(s,d=0.15): w.write(s+"\n"); w.flush(); time.sleep(d)
import json
seq=[0]
def ev(x,y,b):
    seq[0]=(seq[0]+1)&0xff; v=(x<<20)|(y<<10)|(b<<8)|seq[0]
    c("hatari-debug w $%x %s"%(sym["kdbg_test_mouse"]," ".join("$%02x"%q for q in v.to_bytes(4,"big"))),0.09)
steps=json.load(open(W+"/.ststeps.json")) if os.path.exists(W+"/.ststeps.json") else [["sleep",40],["shot","desk"]]
for s_ in steps:
    if s_[0]=="dbl": ev(s_[1],s_[2],0); time.sleep(0.3); ev(s_[1],s_[2],1); ev(s_[1],s_[2],0); ev(s_[1],s_[2],1); ev(s_[1],s_[2],0)
    elif s_[0]=="clk": ev(s_[1],s_[2],0); time.sleep(0.3); ev(s_[1],s_[2],1); ev(s_[1],s_[2],0)
    elif s_[0]=="key": c("hatari-event keypress %s"%s_[1],0.3)
    elif s_[0]=="sleep": time.sleep(s_[1])
    elif s_[0]=="mem": c("hatari-debug m $%x %d"%(sym[s_[1]],s_[2]),0.3)
    elif s_[0]=="r": c("hatari-debug r",0.3)
    elif s_[0]=="shot": c("hatari-debug screenshot /tmp/sts-%s.png"%s_[1],0.8)
c("hatari-shortcut quit",0.5)
try: p.wait(timeout=10)
except Exception: p.kill(); p.wait()
if os.path.exists(W+"/.stfsck"):
    import struct
    d=open(img,"rb"); root=d.read(512); start=struct.unpack(">I",root[0x1C6+4:0x1C6+8])[0]
    d.seek(start*512); b=d.read(512); bps=struct.unpack("<H",b[11:13])[0]; res=struct.unpack("<H",b[14:16])[0]; spf=struct.unpack("<H",b[22:24])[0]
    d.seek(start*512+res*bps); f1=d.read(spf*bps); f2=d.read(spf*bps)
    for i in range(0,len(f1),2):
        if f1[i:i+2]!=f2[i:i+2]: print("FAT diff cluster",i//2,f1[i:i+2].hex(),f2[i:i+2].hex())
os.unlink(img)
for f in os.listdir("/tmp"):
    if f.startswith("sts-"): shutil.move("/tmp/"+f,out+"/"+f[4:])
print(sorted(os.listdir(out)))
