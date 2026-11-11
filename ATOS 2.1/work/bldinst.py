import subprocess
P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
exec(open(P+"/work/bldt.py").read())
print(subprocess.run(["python3",P+"/tools/install_boot_sys.py","--directory","SYSTEM",P+"/work/reltest.img",P+"/build/system/KERNEL.SYS"],capture_output=True,text=True).stdout)
exec(open(P+"/work/hwrepro.py").read())
