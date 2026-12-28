# EmuTOS RAM-TOS for the ATOS exclusive ST mode (-DATOS_EXCL), UK = 50 Hz.
# Two TT-RAM profiles: STTOS.IMG (64 MB, TF536) and STTOS16.IMG (16 MB, PAK68/3+FRAK).
import subprocess, os, shutil
env = dict(os.environ)
env["PATH"] = "/usr/local/bin:/usr/local/bin:" + os.path.expanduser("~/cross-mint/bin") + ":" + env["PATH"]
for d in __import__("glob").glob(os.path.expanduser("~/cross-mint/*/bin")):
    env["PATH"] = d + ":" + env["PATH"]
P = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # ATOS 2.1/
make = None
os.makedirs(P + "/work", exist_ok=True)
log = open(P + "/work/build_sttos.log", "w")
allrc = 0
for name, extra in (("STTOS", ""), ("STTOS16", " -DATOS_TT16")):
    B = os.path.join(env.get("TMPDIR", "/tmp"), "atos-sttos-" + name)
    shutil.rmtree(B, ignore_errors=True)
    subprocess.run(["rsync", "-a", "--exclude", "*.przed*", P + "/port/emutos/", B + "/"], check=True)
    make = shutil.which("gmake", path=env["PATH"]) or "make"
    rc = 1
    for attempt in range(3):
        r = subprocess.run([make, "256", "ELF=1", "COUNTRY=uk", "DEF=-DTARGET_PRG -DATOS_EXCL -DCONF_WITH_NOVA=0 -DCONF_WITH_68030_PMMU=0" + extra, "-j4"], cwd=B, env=env,
                           stdout=log, stderr=subprocess.STDOUT)
        rc = r.returncode
        if rc == 0:
            break
    log.write("\n%s rc=%d\n" % (name, rc))
    if rc == 0:
        shutil.copy(B + "/emutos.img", P + "/build/system/%s.IMG" % name)
        if os.path.exists(B + "/emutos.map"):
            shutil.copy(B + "/emutos.map", P + "/build/system/%s.map" % name)
    allrc |= rc
log.write("\nrc=%d\n" % allrc); log.close()
