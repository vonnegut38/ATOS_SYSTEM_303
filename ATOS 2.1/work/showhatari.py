import subprocess, os, time
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; R=D+"/OBRAZY_ATOS_2.1-beta1"
img="/tmp/pokaz-beta1.img"
subprocess.run("pkill -f 'hatari -c'",shell=True); time.sleep(1)
if os.path.exists(img): os.unlink(img)
subprocess.run(["cp","-c",R+"/ATOS21_beta1_IDE_ACSI.img",img],check=True)
args=["-c",A+"/hatari.cfg","--memsize","4","--machine","megast","--cpulevel","3","--cpuclock","32","--tf536","on","--ttram","64",
 "--graphics-card","vofa","--gfx-chip","et4000","--monitor","rgb","--mmu","on","--cpu-exact","off","--compatible","off","--fast-forward","off",
 "--tos",R+"/BIOS_ROM_E00000.bin","--patch-tos","false","--statusbar","false","--borders","false","--zoom","1","--sound","44100",
 "--natfeats","on","--confirm-quit","false","--window","--grab","--ide-master",img]+sum([["--acsi","%d=none"%i] for i in range(8)],[])
log=open(R+"/logs/pokaz-hatari.log","w")
p=subprocess.Popen([A+"/hatari"]+args,stdout=log,stderr=subprocess.STDOUT,start_new_session=True)
time.sleep(4)
subprocess.run(["osascript","-e",'tell application "System Events" to set frontmost of (first process whose unix id is %d) to true'%p.pid])
print("pid",p.pid, "alive", p.poll() is None)
