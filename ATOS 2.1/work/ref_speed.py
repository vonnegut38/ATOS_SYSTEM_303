"""Hatari host speed: _hz_200 ticks per 20 s of wall time, Stardust demo, several CPU configs."""
import os, subprocess, time, re
from pathlib import Path
P = Path(__file__).resolve().parents[1]
out = P / "work" / "ref-ste-sd"
HB = P.parent / "atari-030-port" / "hatari-tf536"
ROM = P.parent / "work" / "emutos-build" / "etos256us.img"
CFGS = {
 "ste030mmu_exact": ["--machine", "ste", "--cpulevel", "3", "--cpuclock", "32", "--compatible", "on", "--cpu-exact", "on", "--mmu", "on"],
 "ste030mmu_noexact": ["--machine", "ste", "--cpulevel", "3", "--cpuclock", "32", "--compatible", "off", "--cpu-exact", "off", "--mmu", "on"],
 "ste030_noexact": ["--machine", "ste", "--cpulevel", "3", "--cpuclock", "32", "--compatible", "off", "--cpu-exact", "off"],
 "ste68000": ["--machine", "ste", "--cpulevel", "0", "--cpuclock", "8"],
}
import sys
FF = "ff" in sys.argv
for name, extra in CFGS.items():
    fifo = out / ("ctl-%s.fifo" % name); fifo.unlink(missing_ok=True)
    cfg = out / "empty.cfg"; cfg.write_text("")
    cmd = [str(HB), "-c", str(cfg)] + extra + ["--memsize", "4", "--monitor", "rgb",
       "--tos", str(ROM), "--harddrive", str(out / "C"), "--gemdos-drive", "C", "--auto", "C:\\TUNNEL.PRG",
       "--sound", "off", "--confirm-quit", "false", "--graphics-card", "none",
       "--ide-master", "none", "--ide-slave", "none", "--cmd-fifo", str(fifo), "--log-file", "/tmp/hs-%s.log" % name]
    if "--tf536" not in extra: cmd += ["--tf536", "off", "--ttram", "0"]
    cmd += ["--fast-forward", "on"] if FF else []
    for i in range(8): cmd += ["--acsi", "%d=none" % i]
    env = dict(os.environ, SDL_VIDEODRIVER="dummy")
    lo = open("/tmp/hs-%s.out" % name, "w")
    proc = subprocess.Popen(cmd, stdout=lo, stderr=subprocess.STDOUT, env=env)
    for _ in range(100):
        if fifo.exists(): break
        time.sleep(0.1)
    w = open(fifo, "w")
    time.sleep(10)
    w.write("hatari-debug info video\n"); w.flush(); t0 = time.time()
    time.sleep(20)
    w.write("hatari-debug info video\n"); w.flush(); t1 = time.time()
    time.sleep(1); proc.kill(); proc.wait(); lo.close()
    txt = open("/tmp/hs-%s.out" % name).read()
    v = [int(x) for x in re.findall(r"VBL counter\s*: (\d+)", txt)]
    print(name, v, ("%.0f%% real time" % ((v[1]-v[0]) / 50.0 / (t1 - t0) * 100)) if len(v) >= 2 else txt[-300:])
