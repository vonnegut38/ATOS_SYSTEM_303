"""Boot profile of the user's ATOS image (a copy): PC samples every 50 ms of
wall time plus VBL counter and a screenshot each second, from power-on until
the desktop has been up a few seconds.  Then cursor phase: mouse moved by the
kernel variables while PC is sampled.  Output: work/bootprof.txt + shots."""
import os, subprocess, time, re, shutil, sys
A = "/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W = P + "/work"
IMG = W + "/prof.img"; FIFO = "/tmp/prof.fifo"; OUT = W + "/prof"; os.makedirs(OUT, exist_ok=True)
shutil.copy(A + "/ATOS.img", IMG)
NEW = "new" in sys.argv[1:] or os.path.exists(W + "/.profnew")
BIOS = A + "/BIOS.bin"
if NEW:
    subprocess.run(["python3", P + "/tools/install_boot_sys.py", IMG, P + "/build/system/KERNEL.SYS"], capture_output=True)
    BIOS = P + "/build/bios_mste.bin"
if os.path.exists(FIFO): os.unlink(FIFO)
args = ["-c", A + "/hatari.cfg", "--machine", "megast", "--cpulevel", "3", "--cpuclock", "32", "--memsize", "4",
        "--ttram", "64", "--tf536", "on", "--graphics-card", "vofa", "--gfx-chip", "et4000", "--monitor", "rgb",
        "--mmu", "on", "--cpu-exact", "off", "--compatible", "off", "--fast-forward", "off", "--ide-master", IMG,
        "--tos", BIOS, "--patch-tos", "false", "--statusbar", "false", "--borders", "false",
        "--sound", "off", "--natfeats", "on", "--confirm-quit", "false", "--cmd-fifo", FIFO, "--log-file", "/tmp/prof.log"]
for i in range(8): args += ["--acsi", "%d=none" % i]
env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
lo = open("/tmp/prof.out", "w")
t0 = time.time()
proc = subprocess.Popen([A + "/hatari"] + args, stdout=lo, stderr=subprocess.STDOUT, env=env)
for _ in range(200):
    if os.path.exists(FIFO): break
    time.sleep(0.05)
w = open(FIFO, "w")
def c(s): w.write(s + "\n"); w.flush()
ks = {}
for l in subprocess.run("/usr/local/bin/m68k-elf-nm '%s/build/system/kernel.elf'" % P, shell=True, capture_output=True, text=True).stdout.splitlines():
    p = l.split()
    if len(p) == 3 and p[2] in ("ksess_mx", "ksess_my"): ks[p[2]] = int(p[0], 16)
mark = open(W + "/bootprof.txt", "w")
OUT = OUT + ("-new" if NEW else ""); os.makedirs(OUT, exist_ok=True)
sec = 0
BOOT = 45.0
while time.time() - t0 < BOOT:
    c("hatari-debug r"); time.sleep(0.05)
    if time.time() - t0 >= sec:
        mark.write("T %d\n" % sec); mark.flush()
        c("hatari-debug info video")
        c("hatari-debug screenshot /tmp/prof-%02d.png" % sec); sec += 1
mark.write("CURSOR\n"); mark.flush()
c("hatari-debug info video")
# cursor phase: sweep the pointer across the desktop for 10 s
t1 = time.time(); k = 0
while time.time() - t1 < 10:
    x = 100 + (k * 13) % 600; y = 100 + (k * 7) % 400; k += 1
    for nm, v in (("ksess_mx", x), ("ksess_my", y)):
        c("hatari-debug w $%x %s" % (ks[nm], " ".join("$%02x" % b for b in v.to_bytes(4, "big"))))
    c("hatari-debug r"); time.sleep(0.04)
c("hatari-debug info video"); time.sleep(1)
proc.kill(); proc.wait(); lo.close()
for f in os.listdir("/tmp"):
    if f.startswith("prof-") and f.endswith(".png"): shutil.move("/tmp/" + f, OUT + "/" + f)
shutil.copy("/tmp/prof.out", W + ("/prof-new.out" if NEW else "/prof.out"))
print("ok", k, "moves")
