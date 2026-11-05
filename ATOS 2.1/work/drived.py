"""Resident driver for the user's Hatari: holds /tmp/atos-gry.fifo open and runs
probe-style tokens appended to work/drive.q (m:X,Y dbl k:SC w:S shot:NAME)."""
import os, subprocess, time, shutil
P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W = P + "/work"
FIFO = "/tmp/atos-gry.fifo"; OUT = W + "/drive"; Q = W + "/drive.q"; LOG = W + "/drive.log"
os.makedirs(OUT, exist_ok=True)
ks = {}
for l in subprocess.run("/usr/local/bin/m68k-elf-nm '%s/build/system/kernel.elf'" % P, shell=True, capture_output=True, text=True).stdout.splitlines():
    p = l.split()
    if len(p) == 3 and p[2] in ("ksess_mx", "ksess_my"): ks[p[2]] = int(p[0], 16)
w = open(FIFO, "w")
log = open(LOG, "a")
def cmd(c, d=0.5):
    w.write(c + "\n"); w.flush(); time.sleep(d)
log.write("start %s\n" % ks); log.flush()
while True:
    try:
        t = open(Q).read()
    except OSError:
        t = ""
    if not t.strip():
        time.sleep(0.3); continue
    open(Q, "w").close()
    for tok in t.split():
        log.write(tok + "\n"); log.flush()
        if tok == "quit": raise SystemExit
        if tok.startswith("m:"):
            ks = {}
            for l in subprocess.run("/usr/local/bin/m68k-elf-nm '%s/build/system/kernel.elf'" % P, shell=True, capture_output=True, text=True).stdout.splitlines():
                p_ = l.split()
                if len(p_) == 3 and p_[2] in ("ksess_mx", "ksess_my"): ks[p_[2]] = int(p_[0], 16)
            log.write("ks %s\n" % ks); log.flush()
            x, y = (int(v) for v in tok[2:].split(","))
            for nm, v in (("ksess_mx", x), ("ksess_my", y)):
                cmd("hatari-debug w $%x %s" % (ks[nm], " ".join("$%02x" % c for c in v.to_bytes(4, "big"))), 0.4)
        elif tok.startswith("dbg:"): cmd("hatari-debug " + tok[4:].replace("_", " "), 0.6)
        elif tok.startswith("sc:"): cmd("hatari-shortcut " + tok[3:], 0.5)
        elif tok.startswith("ev:"): cmd("hatari-event " + tok[3:].replace("_", " "), 0.3)
        elif tok == "dbl": cmd("hatari-event doubleclick", 0.6)
        elif tok.startswith("k:"):
            cmd("hatari-event keydown " + tok[2:], 0.15); cmd("hatari-event keyup " + tok[2:], 0.5)
        elif tok.startswith("w:"): time.sleep(float(tok[2:]))
        elif tok.startswith("shot:"):
            if os.path.exists("/tmp/drv.png"): os.unlink("/tmp/drv.png")
            cmd("hatari-debug screenshot /tmp/drv.png", 1.2)
            if os.path.exists("/tmp/drv.png"): shutil.copy("/tmp/drv.png", OUT + "/" + tok[5:] + ".png")
            else: log.write("shot failed\n")
    log.write("idle\n"); log.flush()
