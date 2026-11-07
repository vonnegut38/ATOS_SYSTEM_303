import subprocess, shutil, time, os
A="/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W=P+"/work"
subprocess.run("pkill -f 'hatari -c ./hatari.cfg'; pkill -f 'cmd-fifo /tmp/dbl.fifo'", shell=True); time.sleep(3)
if not os.path.exists(A+"/ATOS-przed-faster-20261107.img"): shutil.copy2(A+"/ATOS.img", A+"/ATOS-przed-faster-20261107.img")
for dst, src in (("\\SYSTEM", W+"/upsys"), ("\\GAMES", W+"/upgame")):
    r=subprocess.run(["python3",P+"/tools/install_tree.py",A+"/ATOS.img",dst,src],capture_output=True,text=True); print(r.stdout[-300:], r.stderr[-300:])
print(subprocess.run(["python3",P+"/tools/img_dir.py",A+"/ATOS.img","\\GAMES\\FASTER"],capture_output=True,text=True).stdout)
subprocess.run(["open", A+"/URUCHOM_ATOS_GRY.command"]); time.sleep(5)
print(subprocess.run("ps ax | grep -c '[h]atari -c ./hatari.cfg'", shell=True, capture_output=True, text=True).stdout)
