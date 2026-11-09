import subprocess, os
P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
env=dict(os.environ, PATH="/usr/local/bin:"+os.environ.get("PATH",""))
r=subprocess.run("cd '%s' && gmake TOS=1 build/bios_mste.bin build/system/ATOSBIOS.IMG build/system/ATOSBOOT.PRG build/system/KERNEL.SYS build/system/ACSI.SYS 2>&1 | grep -v -e '^m68k-elf-gcc' -e '^printf' -e 'RWX' | tail -30; ls -la build/bios_mste.bin build/system/ATOSBIOS.IMG build/system/ATOSBOOT.PRG build/system/KERNEL.SYS" % P, shell=True, capture_output=True, text=True, env=env)
print(r.stdout[-5000:], r.stderr[-2000:])
