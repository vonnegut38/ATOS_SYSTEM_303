import subprocess, shutil, time, os
A="/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W=P+"/work"
subprocess.run("pkill -f 'hatari -c ./hatari.cfg'; pkill -f 'cmd-fifo /tmp/dbl.fifo'", shell=True); time.sleep(3)
if not os.path.exists(A+"/ATOS-przed-pak3-20261108.img"): shutil.copy2(A+"/ATOS.img", A+"/ATOS-przed-pak3-20261108.img")
print(subprocess.run(["python3",P+"/tools/install_boot_sys.py",A+"/ATOS.img",P+"/build/system/KERNEL.SYS"],capture_output=True,text=True).stdout[-200:])
r=subprocess.run(["python3",P+"/tools/install_tree.py",A+"/ATOS.img","\\SYSTEM",W+"/upsys"],capture_output=True,text=True); print(r.stdout[-300:], r.stderr[-300:])
shutil.copy(P+"/build/system/HWTEST.TOS", A+"/DYSK_Z/HWTEST.TOS") if os.path.exists(A+"/DYSK_Z/HWTEST.TOS") else None
subprocess.run(["open", A+"/URUCHOM_ATOS_PAK3.command"]); time.sleep(5)
print(subprocess.run("ps ax | grep '[h]atari -c ./hatari.cfg' | grep -o 'ttram [0-9]*'", shell=True, capture_output=True, text=True).stdout)
