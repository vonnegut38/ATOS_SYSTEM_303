import subprocess, os
os.environ["PATH"] = "/opt/homebrew/bin:/usr/local/bin:" + os.environ["PATH"]
B = "/Users/xxx/Documents/Deepseek_test/atari-030-port/hatari-src/build"
r = subprocess.run(["ninja", "-C", B, "hatari"], capture_output=True, text=True)
open("/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work/build_hatari.log", "w").write(r.stdout[-6000:] + r.stderr[-6000:] + "\nrc=%d\n" % r.returncode)
