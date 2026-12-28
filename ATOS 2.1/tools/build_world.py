# The windowed TOS world (EmuTOS, MACHINE_ATOS_THREAD + WINDOW), both TT-RAM
# profiles: WORLD.IMG (64 MB, TF536) and WORLD16.IMG (16 MB, PAK68/3+FRAK).
import subprocess, os, shutil, struct
env = dict(os.environ)
env["PATH"] = "/usr/local/bin:" + os.path.expanduser("~/cross-mint/bin") + ":" + env["PATH"]
for d in __import__("glob").glob(os.path.expanduser("~/cross-mint/*/bin")):
    env["PATH"] = d + ":" + env["PATH"]
P = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # ATOS 2.1/
os.makedirs(P + "/work", exist_ok=True)
log = open(P + "/work/build_world.log", "w")
allrc = 0
for name, extra in (("WORLD", ""), ("WORLD16", " -DATOS_TT16")):
    B = os.path.join(env.get("TMPDIR", "/tmp"), "atos-world-" + name)
    shutil.rmtree(B, ignore_errors=True)
    subprocess.run(["rsync", "-a", "--exclude", "*.przed*", P + "/port/emutos/", B + "/"], check=True)
    make = shutil.which("gmake", path=env["PATH"]) or "make"
    rc = 1
    for attempt in range(3):
        r = subprocess.run([make, "-k", "emutos.img", "ELF=1", "DEF=-DTARGET_PRG -DMACHINE_ATOS -DMACHINE_ATOS_THREAD -DMACHINE_ATOS_WINDOW" + extra],
                           cwd=B, env=env, stdout=log, stderr=subprocess.STDOUT)
        rc = r.returncode
        if rc == 0:
            break
    if rc == 0 and os.path.exists(B + "/emutos.img"):
        d = open(B + "/emutos.img", "rb").read()
        bra, ver, entry, beg, end = struct.unpack(">HHIII", d[:16])
        log.write("\n%s: %d B entry=%08x os_beg=%08x\n" % (name, len(d), entry, beg))
        shutil.copy(B + "/emutos.img", P + "/build/system/%s.IMG" % name)
        if os.path.exists(B + "/emutos.map"):
            shutil.copy(B + "/emutos.map", P + "/build/system/%s.map" % name)
    log.write("\n%s rc=%d\n" % (name, rc))
    allrc |= rc
log.write("\nrc=%d\n" % allrc); log.close()
