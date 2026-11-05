"""Pointer latency on the desktop: move ksess_mx/my, poll cursor_x/y + VBL."""
import os, subprocess, time, re, shutil, sys
A = "/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; W = P + "/work"
IMG = W + "/prof.img"; FIFO = "/tmp/cur.fifo"
NEW = os.path.exists(W + "/.profnew")
shutil.copy(A + "/ATOS.img", IMG)
BIOS = A + "/BIOS.bin"
if NEW:
    subprocess.run(["python3", P + "/tools/install_boot_sys.py", IMG, P + "/build/system/KERNEL.SYS"], capture_output=True)
    BIOS = P + "/build/bios_mste.bin"
sym = {}
for l in subprocess.run("/usr/local/bin/m68k-elf-nm '%s/build/system/kernel.elf'" % P, shell=True, capture_output=True, text=True).stdout.splitlines():
    p = l.split()
    if len(p) == 3: sym[p[2]] = int(p[0], 16)
if os.path.exists(FIFO): os.unlink(FIFO)
args = ["-c", A + "/hatari.cfg", "--machine", "megast", "--cpulevel", "3", "--cpuclock", "32", "--memsize", "4",
        "--ttram", "64", "--tf536", "on", "--graphics-card", "vofa", "--gfx-chip", "et4000", "--monitor", "rgb",
        "--mmu", "on", "--cpu-exact", "off", "--compatible", "off", "--fast-forward", "off", "--ide-master", IMG,
        "--tos", BIOS, "--patch-tos", "false", "--statusbar", "false", "--borders", "false",
        "--sound", "off", "--natfeats", "on", "--confirm-quit", "false", "--cmd-fifo", FIFO, "--log-file", "/tmp/cur.log"]
for i in range(8): args += ["--acsi", "%d=none" % i]
env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
lo = open("/tmp/cur.out", "w")
proc = subprocess.Popen([A + "/hatari"] + args, stdout=lo, stderr=subprocess.STDOUT, env=env)
for _ in range(200):
    if os.path.exists(FIFO): break
    time.sleep(0.05)
w = open(FIFO, "w")
def c(s): w.write(s + "\n"); w.flush()
time.sleep(40)
def wr(nm, v): c("hatari-debug w $%x %s" % (sym[nm], " ".join("$%02x" % b for b in v.to_bytes(4, "big"))))
NAMES = ["kernel_timer_ticks", "kdbg_wm_calls", "kdbg_frames", "kdbg_total_cycles", "kdbg_cursor_cycles",
         "kdbg_recompose_cycles", "kdbg_flush_calls", "kdbg_flush_words", "kdbg_yield_ok", "g_world_slices", "g_world_slices_skipped", "kdbg_loop_calls"]
def dump(tag):
    c("hatari-debug echo DUMP " + tag); time.sleep(0.12)
    for n in NAMES:
        if n in sym: c("hatari-debug m $%x 4" % sym[n]); time.sleep(0.12)
dump("idle0"); time.sleep(10); dump("idle1")
t1 = time.time(); k = 0
while time.time() - t1 < 10:
    x = 100 + (k * 37) % 600; y = 100 + (k * 23) % 400; k += 1
    wr("ksess_mx", x); time.sleep(0.05); wr("ksess_my", y); time.sleep(0.05)
dump("move1")
c("hatari-debug screenshot /tmp/cur.png"); time.sleep(2.5)
proc.kill(); proc.wait(); lo.close()
shutil.copy("/tmp/cur.out", W + ("/cur-new.out" if NEW else "/cur.out")); shutil.copy("/tmp/cur.png", W + ("/cur-new.png" if NEW else "/cur.png"))
print("ok")
