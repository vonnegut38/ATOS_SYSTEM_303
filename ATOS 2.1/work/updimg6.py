import subprocess, shutil, time, os
A="/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
subprocess.run("pkill -f 'hatari -c ./hatari.cfg'; pkill -f 'cmd-fifo /tmp/dbl.fifo'", shell=True); time.sleep(3)
if not os.path.exists(A+"/ATOS-przed-dyskZ-20261106.img"): shutil.copy2(A+"/ATOS.img", A+"/ATOS-przed-dyskZ-20261106.img")
print(subprocess.run(["python3",P+"/tools/install_boot_sys.py",A+"/ATOS.img",P+"/build/system/KERNEL.SYS"],capture_output=True,text=True).stdout)
print(subprocess.run(["python3",P+"/tools/img_put.py",A+"/ATOS.img","\\SYSTEM\\APP\\DESKTOP.APP",P+"/build/system/DESKTOP.APP"],capture_output=True,text=True).stdout)
for app in ("UNPACK","UNRAR"): print(subprocess.run(["python3",P+"/tools/img_put.py",A+"/ATOS.img","\\SYSTEM\\APP\\%s.APP"%app,P+"/build/system/%s.APP"%app],capture_output=True,text=True).stdout)
subprocess.run(["open", A+"/URUCHOM_ATOS_GRY.command"]); time.sleep(5)
print(subprocess.run("ps ax | grep -c '[h]atari -c ./hatari.cfg'", shell=True, capture_output=True, text=True).stdout)
