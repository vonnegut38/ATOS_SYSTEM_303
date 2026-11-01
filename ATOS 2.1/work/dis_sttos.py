import subprocess,os
os.environ["PATH"]="/usr/local/bin:/usr/local/bin:"+os.path.expanduser("~/cross-mint/bin")+":"+os.environ["PATH"]
f="/Users/xxx/Documents/Deepseek_test/ATOS 2.1/build/system/STTOS.IMG"
out=""
for a,b in ((0x2170,0x21f4),(0x22c0,0x2400)):
    r=subprocess.run(["m68k-elf-objdump","-D","-b","binary","-m","m68k","--adjust-vma=0x2140","--start-address=%d"%a,"--stop-address=%d"%b,f],capture_output=True,text=True)
    out+=r.stdout
open("/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work/sttos.dis","w").write(out)
