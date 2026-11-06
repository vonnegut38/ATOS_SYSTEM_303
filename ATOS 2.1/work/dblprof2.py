"""Double-click latency on the desktop / My Atari: events through the kernel's
test mailbox (kdbg_test_mouse), PC samples every 0.1 s and screenshots every 0.3 s."""
import os, subprocess, time, re, shutil
A = "/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W = P + "/work"
IMG = W + "/prof.img"; FIFO = "/tmp/dbl.fifo"; OUT = W + "/dbl"; os.makedirs(OUT, exist_ok=True)
shutil.copy(A + "/ATOS.img", IMG)
print(subprocess.run(["python3", P + "/tools/install_boot_sys.py", IMG, P + "/build/system/KERNEL.SYS"], capture_output=True, text=True).stdout[-300:])
print(subprocess.run(["python3", P + "/tools/img_put.py", IMG, "\\SYSTEM\\APP\\DESKTOP.APP", P + "/build/system/DESKTOP.APP"], capture_output=True, text=True).stdout[-200:])
sym = {}
for l in subprocess.run("/usr/local/bin/m68k-elf-nm '%s/build/system/kernel.elf'" % P, shell=True, capture_output=True, text=True).stdout.splitlines():
    p = l.split()
    if len(p) == 3: sym[p[2]] = int(p[0], 16)
if os.path.exists(FIFO): os.unlink(FIFO)
args = ["-c", A + "/hatari.cfg", "--machine", "megast", "--cpulevel", "3", "--cpuclock", "32", "--memsize", "4",
        "--ttram", "64", "--tf536", "on", "--graphics-card", "vofa", "--gfx-chip", "et4000", "--monitor", "rgb",
        "--mmu", "on", "--cpu-exact", "off", "--compatible", "off", "--fast-forward", "off", "--ide-master", IMG,
        "--tos", A + "/BIOS.bin", "--patch-tos", "false", "--statusbar", "false", "--borders", "false",
        "--sound", "off", "--natfeats", "on", "--confirm-quit", "false", "--cmd-fifo", FIFO, "--log-file", "/tmp/dbl.log"]
for i in range(8): args += ["--acsi", "%d=none" % i]
env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
lo = open("/tmp/dbl.out", "w")
proc = subprocess.Popen([A + "/hatari"] + args, stdout=lo, stderr=subprocess.STDOUT, env=env)
for _ in range(200):
    if os.path.exists(FIFO): break
    time.sleep(0.05)
w = open(FIFO, "w")
def c(s, d=0.1): w.write(s + "\n"); w.flush(); time.sleep(d)
seq = [0]
def ev(x, y, b):
    seq[0] = (seq[0] + 1) & 0xff
    v = (x << 20) | (y << 10) | (b << 8) | seq[0]
    c("hatari-debug w $%x %s" % (sym["kdbg_test_mouse"], " ".join("$%02x" % q for q in v.to_bytes(4, "big"))), 0.09)
def dbl(x, y, tag):
    ev(x, y, 0); time.sleep(0.2)
    c("hatari-debug echo MARK %s" % tag)
    ev(x, y, 1); ev(x, y, 0); ev(x, y, 1); ev(x, y, 0)
    t0 = time.time(); n = 0
    while time.time() - t0 < 4.0:
        c("hatari-debug r", 0.1)
        if n % 3 == 0:
            c("hatari-debug screenshot /tmp/dbl-%s-%02d.png" % (tag, n // 3), 0.05)
        n += 1
def on(v):
    c("hatari-debug w $%x $%02x" % (sym["kdbg_pcprof_on"], v), 0.12)
time.sleep(34)
c("hatari-debug echo SYM ticks=%x" % sym["kernel_timer_ticks"], 0.1)
for rep in range(4):
    x, y, cx, cy = (650, 50, 646, 48)
    ev(x, y, 0); time.sleep(0.3)
    c("hatari-debug echo CLICK %d" % rep, 0.1); c("hatari-debug m $%x 4" % sym["kernel_timer_ticks"], 0.1)
    on(1)
    ev(x, y, 1); ev(x, y, 0); ev(x, y, 1); ev(x, y, 0)
    time.sleep(3.0)
    on(0)
    c("hatari-debug m $%x 4" % sym["kdbg_pcprof_n"], 0.1)
    c("hatari-debug screenshot /tmp/dbl-p%d.png" % rep, 1)
    ev(cx, cy, 0); time.sleep(0.3); ev(cx, cy, 1); ev(cx, cy, 0)
    time.sleep(2)
c("hatari-debug savebin /tmp/pcprof.bin $%x %d" % (sym["kdbg_pcprof"], 2048*8), 1)
time.sleep(1)
proc.kill(); proc.wait(); lo.close()
for f in os.listdir("/tmp"):
    if f.startswith("dbl-") and f.endswith(".png"): shutil.move("/tmp/" + f, OUT + "/" + f)
shutil.copy("/tmp/dbl.out", W + "/dbl.out")
if os.path.exists("/tmp/pcprof.bin"): shutil.move("/tmp/pcprof.bin", W + "/pcprof.bin")
print("ok", sym.get("kdbg_test_mouse"))
