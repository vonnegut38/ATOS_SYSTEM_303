import subprocess,os
os.environ["PATH"]="/opt/homebrew/bin:/usr/local/bin:"+os.path.expanduser("~/cross-mint/bin")+":"+os.environ["PATH"]
m="/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/rick/mem-G.bin"
out=""
for a,b in ((0xf280,0xf4c0),(0xf480,0xf700)):
    r=subprocess.run(["m68k-elf-objdump","-D","-b","binary","-m","m68k","--adjust-vma=0x8000","--start-address=%d"%a,"--stop-address=%d"%b,m],capture_output=True,text=True)
    out+=r.stdout
open("/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work/rick/intro.dis","w").write(out)
