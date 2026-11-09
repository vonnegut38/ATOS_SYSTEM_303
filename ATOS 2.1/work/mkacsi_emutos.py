import subprocess, shutil, os, time
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; P=D+"/ATOS 2.1"; W=P+"/work"; O=D+"/OBRAZY_ATOS_20261109"
subprocess.run("pkill -f 'hatari -c'", shell=True); time.sleep(2)
def run(*a):
    r=subprocess.run(list(a),capture_output=True,text=True); print(r.stdout.strip()[-200:], r.stderr.strip()[-200:])
img=O+"/ATOS_ACSI_PAK3_EMUTOS.img"
shutil.copy(A+"/ATOS.img", img)
run("python3",P+"/tools/install_boot_sys.py",img,P+"/build/system/KERNEL.SYS")
run("python3",P+"/tools/install_tree.py",img,"\\SYSTEM",W+"/upsys")
run("python3",P+"/tools/img_delete.py",img,"\\AUTO\\SYSINFO.PRG")
run("python3",P+"/tools/install_tree.py",img,"\\AUTO",W+"/upauto")
run("python3",P+"/tools/root_nonexec.py",img)
run("python3",P+"/tools/img_dir.py",img,"\\AUTO")
if os.path.exists(O+"/ATOS_ACSI_PAK3.img"): os.rename(O+"/ATOS_ACSI_PAK3.img", O+"/ATOS_ACSI_PAK3_stary-uzywany.img")
