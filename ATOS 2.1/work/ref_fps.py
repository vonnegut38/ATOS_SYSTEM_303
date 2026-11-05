"""Reference: Stardust frames per second on a plain Hatari STE (base address changes)."""
import os, subprocess, time, re
from pathlib import Path
P = Path(__file__).resolve().parents[1]
out = P / "work" / "ref-ste-sd"
HB = P.parent / "atari-030-port" / "hatari-tf536"
ROM = P.parent / "work" / "emutos-build" / "etos256us.img"
fifo = out / "ctl-fps.fifo"; fifo.unlink(missing_ok=True)
cfg = out / "empty.cfg"; cfg.write_text("")
cmd = [str(HB), "-c", str(cfg), "--machine", "ste", "--cpulevel", "0", "--cpuclock", "8", "--memsize", "4", "--monitor", "rgb",
   "--tos", str(ROM), "--harddrive", str(out / "C"), "--gemdos-drive", "C", "--auto", "C:\\TUNNEL.PRG",
   "--sound", "off", "--confirm-quit", "false", "--graphics-card", "none", "--tf536", "off", "--ttram", "0",
   "--ide-master", "none", "--ide-slave", "none", "--cmd-fifo", str(fifo), "--log-file", "/tmp/fps.log", "--trace-file", "/tmp/fpst.log"]
for i in range(8): cmd += ["--acsi", "%d=none" % i]
env = dict(os.environ, SDL_VIDEODRIVER="dummy")
lo = open("/tmp/fps.out", "w")
proc = subprocess.Popen(cmd, stdout=lo, stderr=subprocess.STDOUT, env=env)
for _ in range(100):
    if fifo.exists(): break
    time.sleep(0.1)
w = open(fifo, "w")
def cmdw(c): w.write(c + "\n"); w.flush()
time.sleep(30)                       # title -> tunnel (as in the earlier reference shots)
cmdw("hatari-event keydown 57"); time.sleep(0.2); cmdw("hatari-event keyup 57")
time.sleep(10)
cmdw("hatari-debug info video")
cmdw("hatari-debug trace video_ste")
time.sleep(20)
cmdw("hatari-debug trace none")
cmdw("hatari-debug info video")
cmdw("hatari-debug screenshot /tmp/fps-shot.png")
time.sleep(1); proc.kill(); proc.wait(); lo.close()
txt = open("/tmp/fps.out").read()
v = [int(x) for x in re.findall(r"VBL counter\s*: (\d+)", txt)]
a = txt.find("VBL counter"); b = txt.rfind("VBL counter")
tr = open("/tmp/fpst.log", errors="replace").read()
vals = re.findall(r"write ste video base=0x([0-9a-f]+)", tr)
ch = 0; last = None
for x in vals:
    if x != last: ch += 1; last = x
print("VBL", v, "base writes", len(vals), "changes", ch, "fps %.1f" % (ch * 50.0 / (v[1] - v[0])) if len(v) > 1 else "")
print(sorted(set(vals))[:10])
import shutil; shutil.copy("/tmp/fps-shot.png", str(out / "fps-shot.png"))
