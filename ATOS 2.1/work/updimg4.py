import subprocess, shutil, time, os
A="/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
subprocess.run("pkill -f drived.py; pkill -f 'hatari -c ./hatari.cfg'", shell=True); time.sleep(3)
for src,dst in ((A+"/ATOS.img",A+"/ATOS-przed-dblclick-20261106.img"),(A+"/URUCHOM_ATOS_GRY.command",A+"/URUCHOM_ATOS_GRY.command.przed-grab-20261106")):
    if not os.path.exists(dst): shutil.copy2(src,dst)
print(subprocess.run(["python3",P+"/tools/install_boot_sys.py",A+"/ATOS.img",P+"/build/system/KERNEL.SYS"],capture_output=True,text=True).stdout)
print(subprocess.run(["python3",P+"/tools/img_put.py",A+"/ATOS.img","\\SYSTEM\\APP\\DESKTOP.APP",P+"/build/system/DESKTOP.APP"],capture_output=True,text=True).stdout)
L=A+"/URUCHOM_ATOS_GRY.command"; s=open(L).read()
if "--grab" not in s: s=s.replace("--window ","--window --grab "); open(L,"w").write(s)
os.chmod(L,0o700)
subprocess.run(["open", L]); time.sleep(6)
print(subprocess.run("ps ax | grep -c '[h]atari -c ./hatari.cfg'", shell=True, capture_output=True, text=True).stdout)
