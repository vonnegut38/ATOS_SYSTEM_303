import subprocess, os, time, shutil
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; O=D+"/OBRAZY_ATOS_20261109"; W=D+"/ATOS 2.1/work"
for f in ("URUCHOM_IDE_TF536.command","URUCHOM_ACSI_PAK3.command"): os.chmod(O+"/"+f,0o755)
common=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off","--tos",O+"/BIOS_ROM_MEGAST_E00000.bin","--patch-tos","false","--sound","off","--natfeats","on","--confirm-quit","false"]
cases={"ide":["--ttram","64","--ide-master","/tmp/v.img","--acsi","0=none"],"acsi":["--ttram","16","--ide-master","none","--acsi","0=/tmp/v.img"]}
src={"ide":O+"/ATOS_IDE_TF536.img","acsi":O+"/ATOS_ACSI_PAK3.img"}
env=dict(os.environ,SDL_VIDEODRIVER="dummy",SDL_AUDIODRIVER="dummy")
for k in ("ide","acsi"):
    shutil.copy(src[k],"/tmp/v.img"); fifo="/tmp/v.fifo"
    if os.path.exists(fifo): os.unlink(fifo)
    p=subprocess.Popen([A+"/hatari"]+common+cases[k]+["--cmd-fifo",fifo],stdout=open("/tmp/v.out","w"),stderr=subprocess.STDOUT,env=env)
    for _ in range(100):
        if os.path.exists(fifo): break
        time.sleep(0.1)
    w=open(fifo,"w"); time.sleep(55)
    w.write("hatari-debug screenshot /tmp/v-%s.png\n"%k); w.flush(); time.sleep(2)
    p.kill(); p.wait(); shutil.move("/tmp/v-%s.png"%k, W+"/dbl/v-%s.png"%k); print(k,"ok")
