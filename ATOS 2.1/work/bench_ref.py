"""Run TOSBENCH.PRG on a reference machine (plain Hatari, EmuTOS 256k, GEMDOS C:).

    python3 bench_ref.py <machine> <mhz> <outdir>
Writes <outdir>/C/BENCH.TXT (by the program), <outdir>/shot.png, <outdir>/hatari.log.
"""
import os, subprocess, sys, time
from pathlib import Path
m, mhz, out = sys.argv[1], sys.argv[2], Path(sys.argv[3])
P = Path(__file__).resolve().parents[1]
HB = P.parent / "atari-030-port" / "hatari-tf536"
ROM = P.parent / "work" / "emutos-build" / "etos256us.img"
fifo = out / "ctl.fifo"
fifo.unlink(missing_ok=True)
cfg = out / "empty.cfg"; cfg.write_text("")
cmd = [str(HB), "-c", str(cfg), "--machine", m, "--cpuclock", mhz, "--memsize", "4", "--monitor", "mono",
       "--tos", str(ROM), "--harddrive", str(out / "C"), "--gemdos-drive", "C",
       "--sound", "off", "--confirm-quit", "false", "--disable-video", "off",
       "--graphics-card", "none", "--tf536", "off", "--ttram", "0",
       "--ide-master", "none", "--ide-slave", "none", "--cmd-fifo", str(fifo), "--log-file", str(out / "hatari.log")]
for i in range(8):
    cmd += ["--acsi", "%d=none" % i]
env = dict(os.environ, SDL_VIDEODRIVER="dummy")
proc = subprocess.Popen(cmd, stdout=open(out / "out.log", "w"), stderr=subprocess.STDOUT, env=env)
for _ in range(100):
    if fifo.exists(): break
    time.sleep(0.1)
w = open(fifo, "w")
res = out / "C" / "BENCH.TXT"
time.sleep(30)
w.write("hatari-debug screenshot %s\n" % (out / "shot30.png")); w.flush()
for _ in range(120):
    if res.exists() and res.stat().st_size > 0: break
    time.sleep(1)
time.sleep(2)
w.write("hatari-debug screenshot %s\n" % (out / "shot.png")); w.flush(); time.sleep(2)
proc.kill(); proc.wait()
print(res.read_text().replace("\r", "").replace("\n", " ") if res.exists() else "NO RESULT")
