import subprocess, os, time, shutil, struct
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; R=D+"/OBRAZY_ATOS_2.1-beta1"; P=D+"/ATOS 2.1"; W=P+"/work"
print(subprocess.run(["python3",P+"/tools/install_boot_sys.py","--directory","SYSTEM",W+"/reltest.img",P+"/build/system/KERNEL.SYS"],capture_output=True,text=True).stdout)
img="/tmp/dc.img"
if os.path.exists(img): os.unlink(img)
subprocess.run(["cp","-c",W+"/reltest.img",img],check=True)
args=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram","64",
 "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off","--fast-forward","off",
 "--tos",R+"/BIOS_ROM_E00000.bin","--patch-tos","false","--statusbar","false","--borders","false","--sound","off","--natfeats","on",
 "--confirm-quit","false","--ide-master",img]+sum([["--acsi","%d=none"%i] for i in range(8)],[])
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
out=W+"/dcshots"; os.makedirs(out,exist_ok=True)
for f in os.listdir(out): os.unlink(os.path.join(out,f))
def boot(tag,shots):
    fifo="/tmp/dc.fifo"
    if os.path.exists(fifo): os.unlink(fifo)
    p=subprocess.Popen([A+"/hatari"]+args+["--cmd-fifo",fifo],stdout=open(out+"/hatari-%s.out"%tag,"w"),stderr=subprocess.STDOUT,env=env)
    for _ in range(100):
        if os.path.exists(fifo): break
        time.sleep(0.05)
    w=open(fifo,"w"); t0=time.time()
    for t in shots:
        time.sleep(max(0,t-(time.time()-t0)))
        w.write("hatari-debug screenshot /tmp/dcs-%s-%02d.png\n"%(tag,t)); w.flush(); time.sleep(0.8)
    p.kill(); p.wait()
boot("a",[40])
# corrupt: a lost 3-cluster chain in the middle of free space
d=open(img,"r+b"); root=d.read(512)
start=struct.unpack(">I",root[0x1C6+4:0x1C6+8])[0]
d.seek(start*512); b=d.read(512)
bps=struct.unpack("<H",b[11:13])[0]; res=struct.unpack("<H",b[14:16])[0]; spf=struct.unpack("<H",b[22:24])[0]
fat0=start*512+res*bps
d.seek(fat0); f=bytearray(d.read(spf*bps))
n=len(f)//2; free=[c for c in range(n//2,n-10) if f[2*c]==0 and f[2*c+1]==0][:3]
for i,c in enumerate(free):
    v=free[i+1] if i<2 else 0xffff
    struct.pack_into("<H",f,2*c,v)
for k in range(2):
    d.seek(fat0+k*spf*bps); d.write(f)
d.close(); print("lost chain at",free)
boot("b",[12,14,16,18,45])
r=subprocess.run(["python3",P+"/tools/fat_fsck.py",img,"--part","1"],capture_output=True,text=True)
print(r.stdout[-600:])
boot("c",[30])
os.unlink(img)
for f in os.listdir("/tmp"):
    if f.startswith("dcs-"): shutil.move("/tmp/"+f,out+"/"+f[4:])
print(sorted(os.listdir(out)))
