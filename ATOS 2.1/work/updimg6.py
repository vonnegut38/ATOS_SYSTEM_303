import subprocess, shutil, time, os
A="/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
subprocess.run("pkill -f 'hatari -c ./hatari.cfg'; pkill -f 'cmd-fifo /tmp/dbl.fifo'", shell=True); time.sleep(3)
if not os.path.exists(A+"/ATOS-przed-paste-20261106.img"): shutil.copy2(A+"/ATOS.img", A+"/ATOS-przed-dyskZ-20261106.img")
print(subprocess.run(["python3",P+"/tools/install_boot_sys.py",A+"/ATOS.img",P+"/build/system/KERNEL.SYS"],capture_output=True,text=True).stdout)
W=P+"/work"; os.makedirs(W+"/upapps", exist_ok=True)
for app in ("UNPACK","UNRAR","DESKTOP","FILEOPS"): shutil.copy(P+"/build/system/%s.APP"%app, W+"/upapps/%s.APP"%app)
print(subprocess.run(["python3",P+"/tools/install_tree.py",A+"/ATOS.img","\\SYSTEM\\APP",W+"/upapps"],capture_output=True,text=True).stdout)
subprocess.run(["open", A+"/URUCHOM_ATOS_GRY.command"]); time.sleep(5)
print(subprocess.run("ps ax | grep -c '[h]atari -c ./hatari.cfg'", shell=True, capture_output=True, text=True).stdout)
