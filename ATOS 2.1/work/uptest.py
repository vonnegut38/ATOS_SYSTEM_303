"""Double-click latency on the desktop / My Atari: events through the kernel's
test mailbox (kdbg_test_mouse), PC samples every 0.1 s and screenshots every 0.3 s."""
import os, subprocess, time, re, shutil, json
A = "/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W = P + "/work"
IMG = W + "/prof.img"; FIFO = "/tmp/dbl.fifo"; OUT = W + "/dbl"; os.makedirs(OUT, exist_ok=True)
subprocess.run("pkill -f 'cmd-fifo /tmp/dbl.fifo'", shell=True); time.sleep(1)
shutil.copy(A + "/ATOS.img", IMG)
print(subprocess.run(["python3", P + "/tools/install_boot_sys.py", IMG, P + "/build/system/KERNEL.SYS"], capture_output=True, text=True).stdout[-300:])
print(subprocess.run(["python3", P + "/tools/img_put.py", IMG, "\\SYSTEM\\APP\\DESKTOP.APP", P + "/build/system/DESKTOP.APP"], capture_output=True, text=True).stdout[-120:])
os.makedirs(W + "/upapps", exist_ok=True)
for app in ("UNPACK", "UNRAR", "DESKTOP", "FILEOPS"): shutil.copy(P + "/build/system/%s.APP" % app, W + "/upapps/%s.APP" % app)
r = subprocess.run(["python3", P + "/tools/install_tree.py", IMG, "\\SYSTEM\\APP", W + "/upapps"], capture_output=True, text=True); print(r.stdout[-300:], r.stderr[-300:])
r = subprocess.run(["python3", P + "/tools/install_tree.py", IMG, "\\USERS\\ARCH", W + "/uparch"], capture_output=True, text=True); print(r.stdout[-300:], r.stderr[-300:])
if os.path.isdir(W + "/upsys"):
    r = subprocess.run(["python3", P + "/tools/install_tree.py", IMG, "\\SYSTEM", W + "/upsys"], capture_output=True, text=True); print(r.stdout[-300:], r.stderr[-300:])
if os.path.isdir(W + "/uproot"):
    r = subprocess.run(["python3", P + "/tools/install_tree.py", IMG, "\\", W + "/uproot"], capture_output=True, text=True); print(r.stdout[-300:], r.stderr[-300:])
if os.path.isdir(W + "/upgame"):
    r = subprocess.run(["python3", P + "/tools/install_tree.py", IMG, "\\GAMES", W + "/upgame"], capture_output=True, text=True); print(r.stdout[-300:], r.stderr[-300:])
if os.path.exists(W + "/upmachine.json") and json.load(open(W + "/upmachine.json")).get("auto"):
    subprocess.run(["python3", P + "/tools/img_delete.py", IMG, "\\AUTO\\SYSINFO.PRG"], capture_output=True)
    print(subprocess.run(["python3", P + "/tools/root_nonexec.py", IMG], capture_output=True, text=True).stdout)
    r = subprocess.run(["python3", P + "/tools/install_tree.py", IMG, "\\AUTO", W + "/upauto"], capture_output=True, text=True); print(r.stdout[-300:], r.stderr[-300:])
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
MCH = json.load(open(W + "/upmachine.json")) if os.path.exists(W + "/upmachine.json") else {}
if MCH.get("ttram"): args[args.index("--ttram") + 1] = str(MCH["ttram"])
if MCH.get("cpuclock"): args[args.index("--cpuclock") + 1] = str(MCH["cpuclock"])
if MCH.get("notf"):
    k = args.index("--tf536"); args[k + 1] = "off"; k = args.index("--ttram"); args[k + 1] = "0"
if MCH.get("bios"): args[args.index("--tos") + 1] = MCH["bios"]
if MCH.get("parse"): args += ["--parse", MCH["parse"]]
if MCH.get("trace"): args += ["--trace", MCH["trace"]]
if MCH.get("disk") == "acsi":
    k = args.index("--ide-master"); args[k + 1] = "none"   # hatari.cfg has an IDE master too
    args += ["--acsi", "0=" + IMG] + sum([["--acsi", "%d=none" % i] for i in range(1, 8)], [])
else:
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
def m(n, l=4): c("hatari-debug m $%x %d" % (sym[n], l), 0.12)
head=[0]
def raw(dx, dy):
    h=head[0]
    for k,bv in enumerate((0xf8, dx & 0xff, dy & 0xff)):
        c("hatari-debug w $%x $%02x" % (sym["ikbd_raw_data"] + ((h + k) & 0xff), bv), 0.03)
    head[0]=(h+3)&0xff
    c("hatari-debug w $%x $%02x" % (sym["ikbd_raw_head"], head[0]), 0.03)
def m(n, l=4): c("hatari-debug m $%x %d" % (sym[n], l), 0.12)
def dbl(x, y):
    ev(x, y, 0); time.sleep(0.3); ev(x, y, 1); ev(x, y, 0); ev(x, y, 1); ev(x, y, 0)
def shot(name, wait=0.5): c("hatari-debug screenshot /tmp/dbl-%s.png" % name, wait)
time.sleep(34)
dbl(650, 50); time.sleep(4); shot("u1")
import json
steps = json.load(open(W + "/upsteps.json")) if os.path.exists(W + "/upsteps.json") else []
for st in steps:
    if st[0] == "dbl": dbl(st[1], st[2])
    elif st[0] == "clk": ev(st[1], st[2], 0); time.sleep(0.3); ev(st[1], st[2], 1); ev(st[1], st[2], 0)
    elif st[0] == "rclk": ev(st[1], st[2], 0); time.sleep(0.3); ev(st[1], st[2], 2); ev(st[1], st[2], 0)
    elif st[0] == "sleep": time.sleep(st[1])
    elif st[0] == "shot": shot(st[1], 1)
    elif st[0] == "cmd": c(st[1], 0.5)
    elif st[0] == "key": c("hatari-event keypress %s" % st[1], 0.3)
    elif st[0] == "pcon": c("hatari-debug w $%x $00 $00 $00 $00" % sym["kdbg_pcprof_n"], 0.1); c("hatari-debug w $%x $01" % sym["kdbg_pcprof_on"], 0.1); c("hatari-debug echo T0", 0.05); m("kernel_timer_ticks")
    elif st[0] == "pcoff": c("hatari-debug w $%x $00" % sym["kdbg_pcprof_on"], 0.1); m("kdbg_pcprof_n"); c("hatari-debug savebin /tmp/pcprof.bin $%x %d" % (sym["kdbg_pcprof"], 2048*8), 1)
    elif st[0] == "m": c("hatari-debug echo M " + st[1], 0.1); m(st[1], st[2] if len(st) > 2 else 4)
time.sleep(1)
proc.kill(); proc.wait(); lo.close()
for f in os.listdir("/tmp"):
    if f.startswith("dbl-") and f.endswith(".png"): shutil.move("/tmp/" + f, OUT + "/" + f)
shutil.copy("/tmp/dbl.out", W + "/dbl.out")
if os.path.exists("/tmp/pcprof.bin"): shutil.move("/tmp/pcprof.bin", W + "/pcprof.bin")
print("ok", sym.get("kdbg_test_mouse"))
