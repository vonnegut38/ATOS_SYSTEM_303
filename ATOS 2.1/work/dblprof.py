"""Double-click latency on the desktop / My Atari: events through the kernel's
test mailbox (kdbg_test_mouse), PC samples every 0.1 s and screenshots every 0.3 s."""
import os, subprocess, time, re, shutil
A = "/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W = P + "/work"
IMG = W + "/prof.img"; FIFO = "/tmp/dbl.fifo"; OUT = W + "/dbl"; os.makedirs(OUT, exist_ok=True)
shutil.copy(A + "/ATOS.img", IMG)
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
NAMES=["kernel_timer_ticks","kdbg_total_cycles","kdbg_recompose_cycles","kdbg_deco_cycles","kdbg_cursor_cycles",
       "kdbg_outline_cycles","kdbg_flush_calls","kdbg_flush_words","kdbg_flush_area","kdbg_dmg_px","kdbg_frames","kdbg_wm_calls","kdbg_loop_calls","kdbg_yield_ok"]
def dump(tag):
    c("hatari-debug echo DUMP " + tag, 0.15)
    for n in NAMES:
        if n in sym: c("hatari-debug m $%x 4" % sym[n], 0.15)
time.sleep(34)
for rep in ("open1", "open2"):
    ev(650, 50, 0); time.sleep(0.3)
    dump(rep + "-before")
    ev(650, 50, 1); ev(650, 50, 0); ev(650, 50, 1); ev(650, 50, 0)
    time.sleep(4)
    dump(rep + "-after")
    c("hatari-debug screenshot /tmp/dbl-%s.png" % rep, 1)
    ev(646, 48, 0); time.sleep(0.3); ev(646, 48, 1); ev(646, 48, 0)     # close box
    time.sleep(2)
proc.kill(); proc.wait(); lo.close()
for f in os.listdir("/tmp"):
    if f.startswith("dbl-") and f.endswith(".png"): shutil.move("/tmp/" + f, OUT + "/" + f)
shutil.copy("/tmp/dbl.out", W + "/dbl.out")
print("ok", sym.get("kdbg_test_mouse"))
