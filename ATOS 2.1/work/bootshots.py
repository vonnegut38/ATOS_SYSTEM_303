import subprocess, os, time, shutil, json
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; W=D+"/ATOS 2.1/work"
cfg=json.load(open(W+"/.bootshots.json"))
img="/tmp/bs.img"
if os.path.exists(img): os.unlink(img)
subprocess.run(["cp","-c",cfg["img"],img],check=True)
subprocess.run("pkill -f 'hatari -c'",shell=True); time.sleep(1)
args=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram",str(cfg.get("ttram",64)),
 "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off",
 "--tos",cfg["rom"],"--patch-tos","false","--sound","off","--natfeats","on","--confirm-quit","false","--statusbar","false","--borders","false"]
if cfg.get("disk","ide")=="ide": args+=["--ide-master",img]+sum([["--acsi","%d=none"%i] for i in range(8)],[])
else: args+=["--ide-master","none","--acsi","0="+img]+sum([["--acsi","%d=none"%i] for i in range(1,8)],[])
args+=cfg.get("extra",[])
fifo="/tmp/bs.fifo"
if os.path.exists(fifo): os.unlink(fifo)
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
out=W+"/bootshots"; os.makedirs(out,exist_ok=True)
for f in os.listdir(out): os.unlink(os.path.join(out,f))
p=subprocess.Popen([A+"/hatari"]+args+["--cmd-fifo",fifo],stdout=open(out+"/hatari.out","w"),stderr=subprocess.STDOUT,env=env)
for _ in range(100):
    if os.path.exists(fifo): break
    time.sleep(0.05)
w=open(fifo,"w")
n=cfg.get("frames",28); dt=cfg.get("dt",1.5)
keys={int(k):v for k,v in cfg.get("keys",{}).items()}
for i in range(n):
    if i in keys: w.write("hatari-event %s\n"%keys[i]); w.flush(); time.sleep(0.3)
    w.write("hatari-debug screenshot /tmp/bsf%03d.png\n"%i); w.flush(); time.sleep(dt)
p.kill(); p.wait(); os.unlink(img)
for f in sorted(os.listdir("/tmp")):
    if f.startswith("bsf") and f.endswith(".png"): shutil.move("/tmp/"+f, out+"/"+f[2:])
print("frames",len(os.listdir(out)))
