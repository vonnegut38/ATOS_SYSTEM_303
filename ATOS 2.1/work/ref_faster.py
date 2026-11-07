import subprocess, time, os, shutil
A="/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; W="/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work"
ST="/Users/xxx/Downloads/faster_atari_ste_v1_0.zip"
os.makedirs("/tmp/fz", exist_ok=True); subprocess.run(["unzip","-o","-q",ST,"-d","/tmp/fz"])
img="/tmp/fz/faster_atari_ste_v1_0/faster_atari_ste_v_1_0.st"
FIFO="/tmp/ref.fifo"
if os.path.exists(FIFO): os.unlink(FIFO)
env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
tos=None
for t in ("/Users/xxx/Downloads/emutos-prg256-1.4",): pass
open("/tmp/empty.cfg","w").close()
p=subprocess.Popen([A+"/hatari","-c","/tmp/empty.cfg","--tos","/Users/xxx/Documents/Deepseek_test/work/emutos-build/etos256us.img","--monitor","rgb","--graphics-card","none","--tf536","off","--ttram","0","--cpulevel","0","--cpuclock","8","--machine","ste","--memsize","2","--harddrive",W+"/ref-faster/C","--gemdos-drive","C","--auto","C:\\LEMANS.PRG","--sound","off","--confirm-quit","false","--cmd-fifo",FIFO,"--statusbar","false","--borders","false","--fast-forward","off"],stdout=open("/tmp/ref.out","w"),stderr=subprocess.STDOUT,env=env)
for _ in range(100):
    if os.path.exists(FIFO): break
    time.sleep(0.1)
w=open(FIFO,"w")
def c(s): w.write(s+"\n"); w.flush(); time.sleep(0.3)
for t in (20,30,40):
    time.sleep(10 if t>20 else 20); c("hatari-debug screenshot /tmp/r%d.png"%t)
time.sleep(1); p.kill()
for t in (20,30,40):
    if os.path.exists("/tmp/r%d.png"%t): shutil.move("/tmp/r%d.png"%t, W+"/ref-faster/r%d.png"%t)
print(open("/tmp/ref.out").read()[-800:])
