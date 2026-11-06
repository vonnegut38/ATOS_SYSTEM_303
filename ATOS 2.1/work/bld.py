import subprocess, os
P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
env=dict(os.environ, PATH="/usr/local/bin:"+os.environ.get("PATH",""))
r=subprocess.run("cd '%s' && gmake TOS=1 -j4 build/system/KERNEL.SYS build/system/DESKTOP.APP 2>&1 | grep -E 'error|warning|Error' | head -30; echo done" % P, shell=True, capture_output=True, text=True, env=env)
print(r.stdout, r.stderr)
