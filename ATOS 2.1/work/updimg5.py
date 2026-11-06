import subprocess, shutil, time, os
A="/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W=P+"/work"
subprocess.run("pkill -f 'hatari -c ./hatari.cfg'; pkill -f 'cmd-fifo /tmp/dbl.fifo'", shell=True); time.sleep(3)
if not os.path.exists(A+"/ATOS-przed-unpack-20261106.img"): shutil.copy2(A+"/ATOS.img", A+"/ATOS-przed-unpack-20261106.img")
print(subprocess.run(["python3",P+"/tools/install_boot_sys.py",A+"/ATOS.img",P+"/build/system/KERNEL.SYS"],capture_output=True,text=True).stdout)
print(subprocess.run(["python3",P+"/tools/img_put.py",A+"/ATOS.img","\\SYSTEM\\APP\\DESKTOP.APP",P+"/build/system/DESKTOP.APP"],capture_output=True,text=True).stdout)
os.makedirs(W+"/upapps", exist_ok=True)
for app in ("UNPACK","UNRAR"): shutil.copy(P+"/build/system/%s.APP"%app, W+"/upapps/%s.APP"%app)
r=subprocess.run(["python3",P+"/tools/img_dir.py",A+"/ATOS.img","\\SYSTEM\\APP"],capture_output=True,text=True).stdout
if "UNPACK.APP" in r:
    for app in ("UNPACK","UNRAR"): print(subprocess.run(["python3",P+"/tools/img_put.py",A+"/ATOS.img","\\SYSTEM\\APP\\%s.APP"%app,P+"/build/system/%s.APP"%app],capture_output=True,text=True))
else:
    print(subprocess.run(["python3",P+"/tools/install_tree.py",A+"/ATOS.img","\\SYSTEM\\APP",W+"/upapps"],capture_output=True,text=True).stdout)
r=subprocess.run(["python3",P+"/tools/img_dir.py",A+"/ATOS.img","\\USERS\\DOWNLOAD"],capture_output=True,text=True).stdout
print("DOWNLOAD:", r.replace("\n"," "))
if "T.ZIP" not in r:
    os.makedirs(W+"/upsamples", exist_ok=True)
    for f in ("T.ZIP","M5.LZH","DISK.MSA","R3SUB.RAR","T.ZOO"): shutil.copy(W+"/uparch/"+f, W+"/upsamples/"+f)
    print(subprocess.run(["python3",P+"/tools/install_tree.py",A+"/ATOS.img","\\USERS\\DOWNLOAD",W+"/upsamples"],capture_output=True,text=True).stdout)
subprocess.run(["open", A+"/URUCHOM_ATOS_GRY.command"]); time.sleep(5)
print(subprocess.run("ps ax | grep -c '[h]atari -c ./hatari.cfg'", shell=True, capture_output=True, text=True).stdout)
