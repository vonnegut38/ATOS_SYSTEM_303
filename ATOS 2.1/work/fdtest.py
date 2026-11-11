import subprocess, os, time, shutil
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; O=D+"/OBRAZY_ATOS_2.1-beta2"; W=D+"/ATOS 2.1/work"; P=D+"/ATOS 2.1"
shutil.copy(O+"/ATOS21_beta2_IDE_ACSI.img","/tmp/fd.img")
print(subprocess.run(["python3",P+"/tools/img_delete.py","/tmp/fd.img","\\AUTO\\ATOSBOOT.PRG"],capture_output=True,text=True).stdout[-200:])
args=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram","16",
 "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off",
 "--tos",O+"/ROM_EMUTOS_256K_UK.img","--patch-tos","false","--sound","off","--natfeats","on","--confirm-quit","false",
 "--ide-master","none","--acsi","0=/tmp/fd.img","--disk-a",O+"/ATOS21_beta2_DYSKIETKA.st","--statusbar","false","--borders","false"]
fifo="/tmp/fd.fifo"
if os.path.exists(fifo): os.unlink(fifo)
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
p=subprocess.Popen([A+"/hatari"]+args+["--cmd-fifo",fifo],stdout=open(W+"/demo/fd.out","w"),stderr=subprocess.STDOUT,env=env)
for _ in range(100):
    if os.path.exists(fifo): break
    time.sleep(0.05)
w=open(fifo,"w")
def c(s): w.write(s+"\n"); w.flush()
for i in range(12): c("hatari-event keypress a"); time.sleep(0.4)
t0=time.time()
for t in (20,45,75):
    time.sleep(max(0,t-(time.time()-t0))); c("hatari-debug screenshot /tmp/fd-%02d.png"%t); time.sleep(1)
c("hatari-shortcut quit"); time.sleep(3); p.kill(); p.wait()
for f in os.listdir("/tmp"):
    if f.startswith("fd-") and f.endswith(".png"): shutil.move("/tmp/"+f, W+"/demo/"+f)
print("ok")
