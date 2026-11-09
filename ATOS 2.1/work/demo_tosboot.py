import subprocess, os, time, shutil
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; O=D+"/OBRAZY_ATOS_20261109"; W=D+"/ATOS 2.1/work"
shutil.copy(O+"/ATOS_ACSI_PAK3_EMUTOS.img","/tmp/demo.img")
args=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram","16",
 "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off",
 "--tos",O+"/ROM_EMUTOS_256K_UK.img","--patch-tos","false","--sound","off","--natfeats","on","--confirm-quit","false",
 "--ide-master","none","--acsi","0=/tmp/demo.img","--statusbar","false","--borders","false"]
fifo="/tmp/demo.fifo"
if os.path.exists(fifo): os.unlink(fifo)
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
p=subprocess.Popen([A+"/hatari"]+args+["--cmd-fifo",fifo],stdout=open(W+"/demo/demo.out","w"),stderr=subprocess.STDOUT,env=env)
for _ in range(100):
    if os.path.exists(fifo): break
    time.sleep(0.05)
w=open(fifo,"w"); n=[0]; t0=time.time()
def shot():
    w.write("hatari-debug screenshot /tmp/demo-%03d.png\n"%n[0]); w.flush(); n[0]+=1
for i in range(40): shot(); time.sleep(1.5)
w.write("hatari-shortcut warmreset\n"); w.flush(); time.sleep(0.5)
for j in range(6): w.write("hatari-debug r\n"); w.flush(); time.sleep(0.4)
w.write("hatari-debug echo AFTER\n"); w.flush(); open(W+"/demo/reset_at.txt","w").write(str(n[0]))
for i in range(40): shot(); time.sleep(1.5)
w.write("hatari-debug r\n"); w.flush(); time.sleep(0.5); w.write("hatari-debug m $3f08070 4\n"); w.flush(); time.sleep(1); p.kill(); p.wait()
for f in sorted(os.listdir("/tmp")):
    if f.startswith("demo-") and f.endswith(".png"): shutil.move("/tmp/"+f, W+"/demo/"+f)
print(n[0], open(W+"/demo/reset_at.txt").read())
