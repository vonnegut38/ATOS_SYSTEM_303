import subprocess,os
os.environ["PATH"]="/opt/homebrew/bin:/usr/local/bin:"+os.path.expanduser("~/cross-mint/bin")+":"+os.environ["PATH"]
d="/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work/rick/"
r=subprocess.run(["m68k-elf-objdump","-D","-b","binary","-m","m68k",d+"boot.bin"],capture_output=True,text=True)
open(d+"boot.dis","w").write(r.stdout+r.stderr)
