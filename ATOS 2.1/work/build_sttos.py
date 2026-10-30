# EmuTOS RAM-TOS for the ATOS exclusive ST mode (-DATOS_EXCL), UK = 50 Hz.
import subprocess, os, shutil
env = dict(os.environ)
env["PATH"] = "/opt/homebrew/bin:/usr/local/bin:" + os.path.expanduser("~/cross-mint/bin") + ":" + env["PATH"]
for d in __import__("glob").glob(os.path.expanduser("~/cross-mint/*/bin")):
    env["PATH"] = d + ":" + env["PATH"]
P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
B = os.path.join(env.get("TMPDIR", "/tmp"), "atos-sttos")
shutil.rmtree(B, ignore_errors=True)
subprocess.run(["rsync", "-a", P + "/port/emutos/", B + "/"], check=True)
log = open(P + "/work/build_sttos.log", "w")
make = shutil.which("gmake", path=env["PATH"]) or "make"
rc = 1
for attempt in range(3):
    r = subprocess.run([make, "256", "ELF=1", "COUNTRY=uk", "DEF=-DTARGET_PRG -DATOS_EXCL -DCONF_WITH_NOVA=0 -DCONF_WITH_68030_PMMU=0", "-j4"], cwd=B, env=env,
                       stdout=log, stderr=subprocess.STDOUT)
    rc = r.returncode
    if rc == 0:
        break
log.write("\nrc=%d\n" % rc); log.close()
if rc == 0:
    shutil.copy(B + "/emutos.img", P + "/build/system/STTOS.IMG")
    if os.path.exists(B + "/emutos.map"):
        shutil.copy(B + "/emutos.map", P + "/build/system/STTOS.map")
