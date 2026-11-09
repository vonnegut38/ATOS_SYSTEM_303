import subprocess, shutil, os
D="/Users/xxx/Documents/Deepseek_test"; A=D+"/ATOS_AKTUALNY"; P=D+"/ATOS 2.1"; W=P+"/work"
O=D+"/OBRAZY_ATOS_20261109"; os.makedirs(O+"/AUTO", exist_ok=True)
subprocess.run("pkill -f 'hatari -c ./hatari.cfg'; pkill -f 'cmd-fifo /tmp/dbl.fifo'", shell=True)
def run(*a):
    r=subprocess.run(list(a),capture_output=True,text=True); print(r.stdout[-200:].strip(), r.stderr[-200:].strip())
for name in ("ATOS_IDE_TF536.img","ATOS_ACSI_PAK3.img"):
    img=O+"/"+name
    shutil.copy(A+"/ATOS.img", img)
    run("python3",P+"/tools/install_boot_sys.py",img,P+"/build/system/KERNEL.SYS")
    run("python3",P+"/tools/install_tree.py",img,"\\SYSTEM",W+"/upsys")
    run("python3",P+"/tools/install_tree.py",img,"\\AUTO",W+"/upauto")
    run("python3",P+"/tools/root_nonexec.py",img)
shutil.copy(P+"/build/bios_mste.bin", O+"/BIOS_ROM_MEGAST_E00000.bin")
for f in ("ATOSBOOT.PRG","ATOSBIOS.IMG"): shutil.copy(P+"/build/system/"+f, O+"/AUTO/"+f)
print(os.listdir(O))
