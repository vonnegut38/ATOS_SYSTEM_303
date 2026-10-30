# back to the original Hatari binaries (the mono readback patch is withdrawn)
import shutil, os
D = "/Users/xxx/Documents/Deepseek_test"
for dst in (D + "/display-demo/hatari-scalony-20261017", D + "/atari-030-port/hatari-joy", D + "/atari-030-port/hatari-tf536"):
    if os.path.exists(dst + ".orig"):
        shutil.copy2(dst + ".orig", dst + ".new"); os.replace(dst + ".new", dst); os.remove(dst + ".orig"); print("restored", dst)
