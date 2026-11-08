import subprocess, os
P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
env=dict(os.environ, PATH="/usr/local/bin:"+os.environ.get("PATH",""))
r=subprocess.run("cd '%s' && gmake TOS=1 build/system/UNPACK.APP build/system/UNRAR.APP build/system/DESKTOP.APP build/system/FILEOPS.APP build/system/KERNEL.SYS build/system/ATOSRUN.PRG build/system/HWTEST.TOS 2>&1 | grep -v -e '^m68k-elf-gcc' -e '^printf' -e '^python3 tools/patch' -e 'RWX' | head -60; ls -la build/system/UNPACK.APP build/system/UNRAR.APP; /usr/local/bin/m68k-elf-size build/system/unpack.elf build/system/unrar.elf" % P, shell=True, capture_output=True, text=True, env=env)
print(r.stdout[-6000:], r.stderr[-2000:])
