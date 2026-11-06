"""Real window, two renderer settings: emulated VBL per wall second + Hatari CPU%."""
import os, subprocess, time, re, shutil
A = "/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; W = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work"
IMG = W + "/prof.img"; shutil.copy(A + "/ATOS.img", IMG)
res = []
for rend in ("FALSE", "TRUE"):
    cfg = open(A + "/hatari.cfg").read().replace("bUseSdlRenderer = FALSE", "bUseSdlRenderer = " + rend).replace("bUseSdlRenderer = TRUE", "bUseSdlRenderer = " + rend)
    open("/tmp/rend.cfg", "w").write(cfg)
    FIFO = "/tmp/rend.fifo"
    if os.path.exists(FIFO): os.unlink(FIFO)
    args = ["-c", "/tmp/rend.cfg", "--machine", "megast", "--cpulevel", "3", "--cpuclock", "32", "--memsize", "4", "--ttram", "64",
            "--tf536", "on", "--graphics-card", "vofa", "--gfx-chip", "et4000", "--monitor", "rgb", "--mmu", "on",
            "--cpu-exact", "off", "--compatible", "off", "--fast-forward", "off", "--ide-master", IMG, "--tos", A + "/BIOS.bin",
            "--patch-tos", "false", "--statusbar", "false", "--borders", "false", "--zoom", "1", "--sound", "off",
            "--natfeats", "on", "--confirm-quit", "false", "--window", "--cmd-fifo", FIFO, "--log-file", "/tmp/rend.log"]
    for i in range(8): args += ["--acsi", "%d=none" % i]
    lo = open("/tmp/rend.out", "w")
    p = subprocess.Popen([A + "/hatari"] + args, stdout=lo, stderr=subprocess.STDOUT)
    for _ in range(200):
        if os.path.exists(FIFO): break
        time.sleep(0.05)
    w = open(FIFO, "w")
    time.sleep(35)                       # boot to the desktop
    w.write("hatari-debug info video\n"); w.flush(); t0 = time.time()
    time.sleep(1)
    cpu = subprocess.run("ps -o %%cpu= -p %d" % p.pid, shell=True, capture_output=True, text=True).stdout.strip()
    time.sleep(14)
    w.write("hatari-debug info video\n"); w.flush(); t1 = time.time()
    time.sleep(1.5); p.kill(); p.wait(); lo.close()
    v = [int(x) for x in re.findall(r"VBL counter\s*:\s*(\d+)", open("/tmp/rend.out").read())]
    rate = (v[-1] - v[0]) / (t1 - t0) if len(v) >= 2 else None
    res.append((rend, v, rate, cpu))
for r in res: print("SdlRenderer=%s VBL=%s  %.1f VBL/s (desktop 60 Hz)  CPU=%s%%" % (r[0], r[1], r[2] or -1, r[3]))
print(subprocess.run("sysctl -n machdep.cpu.brand_string; pmset -g therm | grep Speed; system_profiler SPDisplaysDataType | grep -E 'Chipset|Resolution|Retina|Display Type' | head -8", shell=True, capture_output=True, text=True).stdout)
