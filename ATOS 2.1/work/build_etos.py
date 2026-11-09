# Plain EmuTOS 256 KB ROM (UK) for Hatari tests of ATOSBOOT.PRG (TOS in ROM).
import subprocess, os, shutil
env = dict(os.environ)
env["PATH"] = "/usr/local/bin:" + env["PATH"]
P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
B = os.path.join(env.get("TMPDIR", "/tmp"), "atos-etos-rom")
shutil.rmtree(B, ignore_errors=True)
subprocess.run(["rsync", "-a", "--exclude", "*.przed*", P + "/port/emutos/", B + "/"], check=True)
log = open(P + "/work/build_etos.log", "w")
make = shutil.which("gmake", path=env["PATH"]) or "make"
for attempt in range(3):
    r = subprocess.run([make, "256", "ELF=1", "COUNTRY=uk", "-j4"], cwd=B, env=env, stdout=log, stderr=subprocess.STDOUT)
    if r.returncode == 0: break
log.write("\nrc=%d\n" % r.returncode); log.close()
import glob
for f in glob.glob(B + "/etos256*.img"):
    shutil.copy(f, P + "/build/" + os.path.basename(f)); print(f)
