# Recreate the base images that went missing (APFS clones, instant):
# atos-v2.img and world-probe.img from atos-v10-clean.img.
import subprocess, os
W = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work"
for n in ("atos-v2.img", "world-probe.img"):
    if not os.path.exists(W + "/" + n):
        r = subprocess.run(["cp", "-c", W + "/atos-v10-clean.img", W + "/" + n])
        print(n, r.returncode)
