import subprocess, os
P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
env=dict(os.environ, PATH="/usr/local/bin:"+os.environ.get("PATH",""))
t=open(P+"/work/.targets").read().split()
r=subprocess.run(["gmake","TOS=1"]+t,cwd=P,capture_output=True,text=True,env=env)
out=[l for l in (r.stdout+r.stderr).splitlines() if not l.startswith(("m68k-elf-gcc","printf")) and "RWX" not in l]
print("\n".join(out[-30:])); print("make rc",r.returncode)
for x in t: 
    p=os.path.join(P,x)
    if os.path.exists(p): print(x, os.path.getsize(p))
