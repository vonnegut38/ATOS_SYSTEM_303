import os, subprocess, time
O="/Users/xxx/Documents/Deepseek_test/OBRAZY_ATOS_20261109"
subprocess.run("pkill -f 'hatari -c'", shell=True); time.sleep(2)
for f in os.listdir(O):
    if f.endswith(".command"): os.chmod(O+"/"+f, 0o755)
subprocess.run(["open", O+"/URUCHOM_ACSI_PAK3_TOS_AUTO.command"]); time.sleep(6)
print(subprocess.run("ps ax | grep '[h]atari -c' | grep -o 'tos [^ ]*'", shell=True, capture_output=True, text=True).stdout)
