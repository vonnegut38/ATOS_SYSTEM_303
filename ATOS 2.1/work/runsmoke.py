import subprocess,os
P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
env=dict(os.environ, PATH="/usr/local/bin:"+os.environ.get("PATH",""))
o=open(P+"/work/.smokeargs").read().split()
subprocess.run("pkill -f 'hatari -c'",shell=True)
r=subprocess.run(["python3",P+"/tools/smoke_test.py",open(P+"/work/.smokedir").read().strip()]+o,cwd=P,capture_output=True,text=True,env=env)
print(r.stdout[-3000:],r.stderr[-2000:])
