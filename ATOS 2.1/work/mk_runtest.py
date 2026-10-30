# run-test.img: atos-aurora.img + \SYSTEM\WORLD.RUN = "\GAMES\YOOMP\YOOMP.PRG"
# (the desktop's double-click path: world_request_run -> TOS.CFG FULLSCREEN=1)
import subprocess, shutil
P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W = P + "/work"
subprocess.run(["cp", "-c", W + "/atos-aurora.img", W + "/run-test.img"])
open(W + "/WORLD.RUN", "w").write("\\GAMES\\YOOMP\\YOOMP.PRG")
r = subprocess.run(["python3", P + "/tools/install_boot_sys.py", W + "/run-test.img", W + "/WORLD.RUN", "--data"])
print("rc", r.returncode)
