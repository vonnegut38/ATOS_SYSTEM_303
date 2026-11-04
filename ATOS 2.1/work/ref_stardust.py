"""Reference: the Stardust demo on a plain Hatari STE (EmuTOS 256k, GEMDOS C:)."""
import os, subprocess, time
from pathlib import Path
P = Path(__file__).resolve().parents[1]
out = P / "work" / "ref-ste-sd"
HB = P.parent / "atari-030-port" / "hatari-tf536"
ROM = P.parent / "work" / "emutos-build" / "etos256us.img"
fifo = out / "ctl.fifo"; fifo.unlink(missing_ok=True)
cfg = out / "empty.cfg"; cfg.write_text("")
cmd = [str(HB), "-c", str(cfg), "--machine", "ste", "--cpuclock", "8", "--memsize", "4", "--monitor", "rgb",
       "--tos", str(ROM), "--harddrive", str(out / "C"), "--gemdos-drive", "C", "--auto", "C:\\TUNNEL.PRG",
       "--sound", "off", "--confirm-quit", "false", "--graphics-card", "none", "--tf536", "off", "--ttram", "0",
       "--ide-master", "none", "--ide-slave", "none", "--cmd-fifo", str(fifo), "--log-file", str(out / "hatari.log")]
for i in range(8):
    cmd += ["--acsi", "%d=none" % i]
env = dict(os.environ, SDL_VIDEODRIVER="dummy")
proc = subprocess.Popen(cmd, stdout=open(out / "out.log", "w"), stderr=subprocess.STDOUT, env=env)
for _ in range(100):
    if fifo.exists(): break
    time.sleep(0.1)
w = open(fifo, "w")
t0 = time.time()
for i, t in enumerate([20, 35, 50, 65, 80, 95, 110, 125, 140]):
    while time.time() - t0 < t: time.sleep(0.2)
    w.write("hatari-debug screenshot /tmp/refsd-s%03d.png\n" % t); w.flush()
    if t == 50:
        w.write("hatari-event keydown 57\n"); w.flush(); time.sleep(0.2)
        w.write("hatari-event keyup 57\n"); w.flush()
time.sleep(2); proc.kill(); proc.wait()
import shutil, glob
for f in glob.glob("/tmp/refsd-s*.png"): shutil.move(f, str(out / os.path.basename(f)))
print("ok")
