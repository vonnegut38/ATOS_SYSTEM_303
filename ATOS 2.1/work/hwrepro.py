import subprocess, os, time, shutil, sys
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; R=D+"/OBRAZY_ATOS_2.1-beta1"; P=D+"/ATOS 2.1"; W=P+"/work"
src=open(W+"/.hwsrc").read().strip() if os.path.exists(W+"/.hwsrc") else R+"/ATOS21_beta1_IDE_ACSI.img"
img="/tmp/hw.img"
if os.path.exists(img): os.unlink(img)
subprocess.run(["cp","-c",src,img],check=True)
print(subprocess.run(["python3",P+"/tools/install_tree.py",img,"\\SYSTEM",W+(open(W+"/.hwrun").read().strip() if os.path.exists(W+"/.hwrun") else "/wrun")],capture_output=True,text=True))
if os.path.exists(W+"/.hwloop"):
    print(subprocess.run(["python3",P+"/tools/install_tree.py",img,"\\TOS\\HWTEST",W+"/wloop"],capture_output=True,text=True))
sym={}
for l in subprocess.run(["/usr/local/bin/m68k-elf-nm",P+"/build/system/kernel.elf"],capture_output=True,text=True).stdout.splitlines():
    p=l.split()
    if len(p)==3: sym[p[2]]=int(p[0],16)
bios=open(W+"/.hwbios").read().strip() if os.path.exists(W+"/.hwbios") else R+"/BIOS_ROM_E00000.bin"
args=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram","64",
 "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off","--fast-forward","off",
 "--tos",bios,"--patch-tos","false","--statusbar","false","--borders","false","--sound","off","--natfeats","on",
 "--confirm-quit","false","--ide-master",img]+sum([["--acsi","%d=none"%i] for i in range(8)],[])
fifo="/tmp/hw.fifo"
if os.path.exists(fifo): os.unlink(fifo)
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
out=W+"/hwshots"; os.makedirs(out,exist_ok=True)
for f in os.listdir(out): os.unlink(os.path.join(out,f))
p=subprocess.Popen([A+"/hatari"]+args+["--cmd-fifo",fifo],stdout=open(out+"/hatari.out","w"),stderr=subprocess.STDOUT,env=env)
for _ in range(100):
    if os.path.exists(fifo): break
    time.sleep(0.05)
w=open(fifo,"w")
def c(s,d=0.15): w.write(s+"\n"); w.flush(); time.sleep(d)
names=["g_world_runs","g_world_window_ended","g_world_window_closed","g_world_kills_asked","g_world_kills_done","g_world_kills_given_up","g_world_slices","g_world_presents","g_world_slices_skipped","g_world_runs_cancelled","kernel_timer_ticks","g_world_slice_time","g_world_boost_slices","kernel_text_delta","kernel_desktop_pid","kdbg_loop_calls","kdbg_loop_cycles"]
def dump(tag):
    c("hatari-debug e echo ==%s"%tag,0.2)
    for n in names:
        if n in sym: c("hatari-debug m $%x 4"%sym[n],0.2)
    c("hatari-debug m $3f00600 24",0.3)
    c("hatari-debug m $3f00750 4",0.3)
    if "kdbg_wloop" in sym: c("hatari-debug m $%x 32"%sym["kdbg_wloop"],0.3)
    if "kdbg_wpres" in sym: c("hatari-debug m $%x 16"%sym["kdbg_wpres"],0.3)
    for q in ("g_world_present_rows","g_world_presents"): c("hatari-debug m $%x 4"%sym[q],0.2)
    if os.path.exists(W+"/.hwframe"):
        import re as _re
        for k in range(6):
            c("hatari-debug m $%x 4"%sym["world_saved_sp"],0.5)
            txt=open(out+"/hatari.out",encoding="latin-1").read()
            mm=_re.findall(r"%08X: (.. .. .. ..)"%sym["world_saved_sp"],txt)
            if mm:
                sp=int(mm[-1].replace(" ",""),16)
                c("hatari-debug m $%x 70"%sp,0.4)
                c("hatari-debug d $%x 8"%(0),0.1)
    if os.path.exists(W+"/.hwpcs") and t==TIMES[-1] and os.path.getsize(W+"/.hwpcs")==0:
        for k in range(80): c("hatari-debug r",0.12)
    if False:
        c("hatari-debug profile on",0.3); time.sleep(5); c("hatari-debug c",0.5); time.sleep(5)
        c("hatari-debug profile stats",0.5); c("hatari-debug profile cycles 40",0.8); c("hatari-debug profile counts 20",0.8)
t0=time.time()
TIMES=eval(open(W+'/.hwtimes').read()) if os.path.exists(W+'/.hwtimes') else [30,40,50,60]
for t in TIMES:
    time.sleep(max(0,t-(time.time()-t0)))
    if False and t==TIMES[0]:
        c("hatari-debug w $%x 0 0 0 0"%sym["kdbg_pcprof_n"],0.3); c("hatari-debug w $%x 1"%sym["kdbg_pcprof_on"],0.3)
    if False and t==TIMES[-1]:
        c("hatari-debug w $%x 0"%sym["kdbg_pcprof_on"],0.3)
        c("hatari-debug savebin /tmp/hwprof.bin $%x $4000"%sym["kdbg_pcprof"],0.8); c("hatari-debug m $%x 4"%sym["kdbg_pcprof_n"],0.3)
    c("hatari-debug screenshot /tmp/hws-%02d.png"%t,0.8); dump(str(t))
p.kill(); p.wait(); os.unlink(img)
for f in os.listdir("/tmp"):
    if f.startswith("hws-"): shutil.move("/tmp/"+f,out+"/"+f[4:])
if os.path.exists("/tmp/hwprof.bin"): shutil.move("/tmp/hwprof.bin",out+"/hwprof.bin")
print(sorted(os.listdir(out)))
print(" ".join("%s=%x"%(n,sym.get(n,0)) for n in names))
