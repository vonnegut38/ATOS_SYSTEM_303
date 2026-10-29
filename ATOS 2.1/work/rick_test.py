# Rick Dangerous (Microplay, STX) in Hatari: does it run on our CPU config?
#   A: Mega ST 68000/8 MHz, TOS 2.06, colour monitor (baseline)
#   B: Mega ST + TF536 68030/32 MHz, 64 MB TT-RAM, TOS 2.06, colour
import sys, time
sys.path.insert(0, "/Users/xxx/Documents/Deepseek_test/ATOS 2.1/atos2-tools")
from atos2_auto import Hatari
P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
TOS = "/Users/xxx/Documents/Deepseek_test/commander/outputs/tos206uk.img"
DISK = P + "/work/rick/RICK.STX"
HB = "/Users/xxx/Documents/Deepseek_test/atari-030-port/hatari-tf536"
SH = P + "/work/rick/"
SS = "/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/rick/"
ETOS = "/Users/xxx/Documents/Deepseek_test/work/emutos-build/etos256us.img"
base = ["--machine", "megast", "--monitor", "rgb", "--disk-a", DISK,
        "--fastfdc", "off", "--acsi", "0=none", "--sound", "off"]
c68k = ["--cpulevel", "0", "--cpuclock", "8", "--ttram", "0"]
c030 = ["--cpulevel", "3", "--cpuclock", "32", "--ttram", "64", "--tf536", "on", "--mmu", "off"]
cfgs = {"A": c68k + ["--tos", TOS, "--memsize", "1"],
        "E": c68k + ["--tos", ETOS, "--memsize", "1"],
        "B": c030 + ["--tos", TOS, "--memsize", "4"],
        "F": c030 + ["--tos", ETOS, "--memsize", "4"],
        "S": c68k + ["--tos", ETOS, "--memsize", "1", "--machine", "st", "--blitter", "off"],
        "T": c68k + ["--tos", TOS, "--memsize", "1", "--machine", "st", "--blitter", "off"]}
which = sys.argv[1:] or open(P + "/work/rick/which").read().split()
out = open(SH + "result.txt", "w")
for c in which:
    h = Hatari(P, log=SH + "h-%s.log" % c, window=False, image=DISK, binary=HB, cfg=False,
               extra=base + cfgs[c] + ["--disable-video", "off"], render=True) if "render" in Hatari.__init__.__code__.co_varnames else \
        Hatari(P, log=SH + "h-%s.log" % c, window=False, image=DISK, binary=HB, cfg=False,
               extra=base + cfgs[c] + ["--disable-video", "off"])
    try:
        for t, keys in ((20, []), (15, ["57"]), (15, [])):
            time.sleep(t)
            for k in keys:
                h.cmd("hatari-event keydown %s" % k, delay=0.15); h.cmd("hatari-event keyup %s" % k, delay=0.5)
            ok = h.screenshot(SS + "shot-%s-%d.png" % (c, int(time.time()) % 100000), settle=1.0)
            out.write("%s t+%d keys=%s shot=%s\n" % (c, t, keys, ok)); out.flush()
        h.cmd("hatari-debug r", delay=1.0)
    finally:
        h.close()
out.write("done\n"); out.close()
