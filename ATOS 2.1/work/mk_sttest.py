# test image: AURORA + \SYSTEM\STMODE.GO ("A") -> straight into the exclusive ST mode
import subprocess, shutil, os
P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
W = P + "/work"
log = open(W + "/mk_sttest.log", "w")
r = subprocess.run(["bash", W + "/mk-aurora.sh"], stdout=log, stderr=subprocess.STDOUT)
shutil.copy(W + "/atos-aurora.img", W + "/st-test.img")
open(W + "/STMODE.GO", "w").write(open(W + "/stmode.txt").read().strip() if os.path.exists(W + "/stmode.txt") else "A")
r2 = subprocess.run(["python3", P + "/tools/install_boot_sys.py", W + "/st-test.img", W + "/STMODE.GO", "--data"], stdout=log, stderr=subprocess.STDOUT)
log.write("rc=%d %d\n" % (r.returncode, r2.returncode)); log.close()
