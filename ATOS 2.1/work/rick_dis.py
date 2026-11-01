import subprocess,os
os.environ["PATH"]="/usr/local/bin:/usr/local/bin:"+os.path.expanduser("~/cross-mint/bin")+":"+os.environ["PATH"]
d="/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work/rick/"
r=subprocess.run(["m68k-elf-objdump","-D","-b","binary","-m","m68k",d+"boot.bin"],capture_output=True,text=True)
open(d+"boot.dis","w").write(r.stdout+r.stderr)

import sys
m="/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/rick/mem-E.bin"
r=subprocess.run(["m68k-elf-objdump","-D","-b","binary","-m","m68k","--adjust-vma=0x10000","--start-address=0x11300","--stop-address=0x11440",m],capture_output=True,text=True)
open(d+"mem-E.dis","w").write(r.stdout+r.stderr)
