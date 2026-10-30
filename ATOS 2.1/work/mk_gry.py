# atos-gry.img: atos-aurora.img + \SYSTEM\STMODE.GO -> ATOS goes straight into
# the exclusive ST mode and runs Yoomp (launcher URUCHOM-YOOMP-ST.command).
import subprocess, os
P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W = P + "/work"
if os.path.exists(W + "/atos-gry.img"): os.remove(W + "/atos-gry.img")
subprocess.run(["cp", "-c", W + "/atos-aurora.img", W + "/atos-gry.img"])
open(W + "/STMODE.GO", "w").write("C C:\\GAMES\\YOOMP\\YOOMP.PRG")
r = subprocess.run(["python3", P + "/tools/install_boot_sys.py", W + "/atos-gry.img", W + "/STMODE.GO", "--data"])
print("rc", r.returncode)
