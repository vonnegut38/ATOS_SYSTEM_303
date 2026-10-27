#!/usr/bin/env python3
"""Boot the MACHINE_ATOS world as a 256k ROM on a plain ST mono, and look at it.

Why a ROM and not the ATOS RAM-TOS path: on a plain ST there is no ATOS console
and no VOFA card, the world's framebuffer is a buffer in ST-RAM and the selftest
points the Shifter at it.  A Hatari screenshot therefore shows *exactly* what
the world drew - the ATOS RAM-TOS path mixed three things (ATOS ROM, VOFA,
world) and produced screenshots that showed neither.

Build the image first:

    make 256 ELF=1 DEF='-DMACHINE_ATOS -DATOS_SELFTEST \\
                       -DATOS_HOST_OBJ=atos_selfhost_table'

Outputs: screenshot, raw framebuffer (savebin) and a PNG decoded from it, plus
the diagnostic counters from the host table.
"""
import re
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from atos2_auto import Hatari

PROJECT = Path("/Users/xxx/Documents/Deepseek_test/ATOS 2.1")
HATARI = "/Users/xxx/Documents/Deepseek_test/atari-030-port/hatari-tf536"
ROM = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("/tmp/emutos-world/emutos.img")
TAG = sys.argv[2] if len(sys.argv) > 2 else "world"
OUT = Path("/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/rom")
OUT.mkdir(parents=True, exist_ok=True)

# atos_selfhost_table from emutos.map (re-read at run time so a rebuild is fine)
def table_addr(rom: Path) -> int:
    mapp = rom.parent / "emutos.map"
    for line in mapp.read_text().splitlines():
        m = re.match(r"\s+0x([0-9a-f]{8})\s+_atos_selfhost_table$", line)
        if m:
            return int(m.group(1), 16)
    raise SystemExit("atos_selfhost_table not in %s" % mapp)

extra = ["--tos", str(ROM), "--machine", "st", "--monitor", "mono",
         "--memsize", "4", "--ttram", "0", "--cpulevel", "1", "--cpuclock", "8",
         "--acsi", "0=none"]
h = Hatari(PROJECT, log=OUT / (TAG + ".log"), window=False,
           image=Path("/dev/null"), binary=HATARI, cfg=False, extra=extra, render=True)
try:
    time.sleep(20)
    print("shot:", h.screenshot(OUT / (TAG + "-screen.png"), settle=1.0), flush=True)
    h.cmd(f"hatari-debug savebin {OUT / (TAG + '-fb.bin')} 0x3f8000 32000")
    time.sleep(1.0)
    try:
        t = table_addr(ROM)
    except SystemExit:
        t = None                 # reference build: no ATOS table to read
    if t is None:
        raise SystemExit(0)
    # struct atos_host: version, hz, vt, planes, screen, st_base, st_size,
    # tt_base, tt_size, flush, set_color, ikbd_read, read_sectors,
    # write_sectors, disk_sectors, pending_ticks, boot_stage, ticks_taken,
    # vdi_calls, vdi_opcode, aes_calls  -> 18 longs before boot_stage
    for name, off in (("boot_stage", 17), ("ticks_taken", 18),
                      ("vdi_calls", 19), ("vdi_opcode", 20), ("aes_calls", 21),
                      ("pending", 16)):
        v = h.read_u32(t + off * 4)
        print("%-12s %s" % (name, ("0x%08x" % v) if v is not None else "?"), flush=True)
finally:
    print("rc", h.close(), flush=True)

# 1 bpp -> PNG, independent of what the video hardware shows
raw = (OUT / (TAG + "-fb.bin")).read_bytes()
if len(raw) < 32000:
    raise SystemExit("savebin produced %d bytes" % len(raw))
subprocess.run([sys.executable, str(PROJECT / "atos2-tools/fb2png.py"),
                str(OUT / (TAG + "-fb.bin")), str(OUT / (TAG + "-fb.png")),
                "640", "400"], check=True)
print("fb.png:", OUT / (TAG + "-fb.png"))
