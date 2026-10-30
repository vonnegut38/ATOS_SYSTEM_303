"""Probe v2: what does the world do to ATOS's hardware after the jump?

Traces (Hatari --trace): mem ($ffff8001 config), io_write (every I/O write with
PC), cpu_exception.  Lines whose PC lies in the world image (0x03000000-
0x03EFFFFF) are the world's; everything else is ATOS ROM/kernel.
Also reads boot_stage, controls and registers through the debugger.

Usage:  python3 probe_mmuconf.py [image]      (default: work/world-go.img)
Result: work/probe-mmuconf.result.txt
"""
import sys, time, re, traceback, os, struct, zlib
from collections import Counter
from pathlib import Path
sys.path.insert(0, "/Users/xxx/Documents/Deepseek_test/ATOS 2.1/atos2-tools")
from atos2_auto import Hatari

P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
HB = "/Users/xxx/Documents/Deepseek_test/atari-030-port/hatari-tf536"
# work/.hb: another Hatari binary (e.g. the one with NF_ATOS_SOUND); NatFeats on
try:
    _hb = open(P + "/work/.hb").read().strip()
except OSError:
    _hb = ""
IMG = sys.argv[1] if len(sys.argv) > 1 else P + "/work/world-go.img"
import os
TAG = os.environ.get("PROBE_TAG", "probe-mmuconf")
TRACE = P + "/work/%s.trace" % TAG
OUT = Path(P + "/work/%s.result.txt" % TAG)
WORLD_PC = re.compile(r"pc[= ]+(?:0x)?(3[0-9a-e][0-9a-f]{5})\b", re.I)

E = ["--machine", "megast", "--cpulevel", "3", "--cpuclock", "32", "--memsize", "4",
     "--ttram", "64", "--tf536", "on", "--graphics-card", "vofa", "--gfx-chip", "et4000",
     "--mono", "--ide-master", IMG,
     "--trace", os.environ.get("PROBE_TRACE", "mem,io_write"), "--trace-file", TRACE]
for i in range(8):
    E += ["--acsi", "%d=none" % i]
# work/.pextra: extra Hatari arguments (one line, split on spaces)
try:
    E += open(P + "/work/.pextra").read().split()
except OSError:
    pass
if _hb:
    HB = _hb
    E += ["--natfeats", "on", "--sound", "44100"]
# Optional floppy in drive A: (work/.floppy = path of a .st image)
try:
    _fl = Path(P + "/work/.floppy").read_text().strip()
except OSError:
    _fl = ""
if _fl:
    E += ["--disk-a", _fl, "--protect-floppy", "off"]

lines = ["image: " + IMG, ""]
def note(s):
    lines.append(s); print(s, flush=True)

h = None
try:
    h = Hatari(P, log=P + "/work/%s.log" % TAG, window=False, image=IMG,
               binary=HB, cfg=True, extra=E, render=True)
    time.sleep(45)
    note("== memory (debugger) ==")
    KT = os.environ.get("KTICKS")
    def snap(label):
        note("-- %s --" % label)
        for name, addr, n in (("host: stage,ticks_taken,vdi,op,aes", 0x3F00040, 20),
                              ("host: pending_ticks 0x3F0003C", 0x3F0003C, 4),
                              ("world: bootflags|shift|bootdev 3F00410", 0x3F00410, 4),
                              ("mailbox magic,seq,done,rc,agent", 0x3F00600, 64),
                              ("hwtest r0..r23 3F00700", 0x3F00700, 96)) + \
                             ((("kernel_timer_ticks " + KT, int(KT, 16), 4),) if KT else ()) + \
                             tuple((n_, int(a_, 16) + (0x446 if n_ == "world_page0" else 0), 64 if n_ in ("g_world_disk_log", "g_world_disk_peek") else 16 if n_ in ("g_world_disk_lasterr", "kdbg_floppy_back") else 64 if n_ in ("kdbg_kind_cyc", "kdbg_kind_n") else 16 if n_ == "kdbg_vbench" else 64 if n_ == "kdbg_vring" else 4) for n_, a_ in
                                   (x.split("=") for x in os.environ.get("KSYMS", "").split() if "=" in x)):
            txt = h.read_mem(hex(addr), str(n), settle=1.0)
            dump = [l for l in txt.splitlines() if re.match(r"^[0-9A-Fa-f]{8}:", l)]
            note("%-40s %s" % (name, " | ".join(dump[:6]) if dump else "(no output)"))
    snap("t=45s")
    time.sleep(5)
    snap("t=50s")
    try:
        shot = "/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/world/%s-atos.png" % TAG
        note("ATOS screen: %s -> %s" % (h.screenshot(shot, settle=1.0), shot))
    except Exception as e:
        note("ATOS screenshot failed: %s" % e)
    # Optional input test: work/.keys = Hatari keypress tokens (e.g. "57" = space).
    try:
        keys = Path(P + "/work/.keys").read_text().split()
    except OSError:
        keys = []
    if keys:
        _ks = dict((nm, int(a, 16)) for nm, a in
                   (x.split("=") for x in os.environ.get("KSYMS", "").split() if "=" in x))
        for k in keys:
            if k.startswith("m:") and "ksess_mx" in _ks:
                # park the pointer: ksess_mx, ksess_my are adjacent 32-bit ints
                x, y = (int(v) for v in k[2:].split(","))
                # the Hatari debugger reads bare numbers as DECIMAL: write $hex bytes
                for nm, v in (("ksess_mx", x), ("ksess_my", y)):
                    if nm in _ks:
                        h.cmd("hatari-debug w $%x %s" % (_ks[nm], " ".join("$%02x" % c for c in v.to_bytes(4, "big"))), delay=0.8)
            elif k.startswith("ev:"):
                h.cmd("hatari-event " + k[3:].replace("_", " "), delay=0.5)
            elif k.startswith("dbg:"):
                h.cmd("hatari-debug " + k[4:].replace("_", " "), delay=0.8)
            elif k.startswith("shot:"):
                h.screenshot("/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/world/%s-%s.png" % (TAG, k[5:]), settle=1.0)
            elif k == "dbl":
                h.cmd("hatari-event doubleclick", delay=0.6)
            elif k.startswith("w:"):
                time.sleep(float(k[2:]))
            elif k.startswith("snap"):
                snap(k)
            else:
                h.cmd("hatari-event keydown %s" % k, delay=0.15)
                h.cmd("hatari-event keyup %s" % k, delay=0.6)
        try:
            _kw = float(Path(P + "/work/.keywait").read_text().strip())
        except (OSError, ValueError):
            _kw = 4.0
        time.sleep(_kw)
        shot2 = "/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/world/%s-atos-keys.png" % TAG
        note("ATOS screen after keys %s: %s -> %s" % (keys, h.screenshot(shot2, settle=1.0), shot2))
        snap("after keys")
    # World KDEBUG ring (ATOS_KLOG builds): 0x03F10000, 64 KB, position at +0xFFF0.
    try:
        kbin = "/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/world/%s-klog.bin" % TAG
        h.cmd("hatari-debug savebin %s 0x3F10000 65536" % kbin, delay=2.0)
        raw = Path(kbin).read_bytes()
        pos = int.from_bytes(raw[0xFFF0:0xFFF4], "big")
        size = 0xFFF0
        text = raw[:min(pos, size)] if pos <= size else raw[pos % size:size] + raw[:pos % size]
        Path(P + "/work/%s-klog.txt" % TAG).write_bytes(text.replace(b"\0", b""))
        note("world klog: %d bytes -> work/%s-klog.txt" % (pos, TAG))
    except Exception as e:
        note("klog dump failed: %s" % e)
    # The world's framebuffer: host table +0x10 is the screen pointer.
    try:
        txt = h.read_mem(hex(0x3F00010), "4", settle=1.0)
        b = [int(t, 16) for l in txt.splitlines() if re.match(r"^[0-9A-Fa-f]{8}:", l)
             for t in l.split(":", 1)[1].split("  ", 1)[0].split()]
        scr = int.from_bytes(bytes(b[:4]), "big")
        binf = "/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/world/%s-fb.bin" % TAG
        h.cmd("hatari-debug savebin %s 0x%x 32000" % (binf, scr), delay=2.0)
        raw = Path(binf).read_bytes()
        rows = b"".join(b"\x00" + bytes(255 - x for x in raw[y*80:(y+1)*80]) for y in range(400))
        def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 640, 400, 1, 0, 0, 0, 0)) + \
              chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")
        pngf = P + "/work/%s-screen.png" % TAG
        Path(pngf).write_bytes(png)
        ink = sum(bin(x).count("1") for x in raw)
        note("screen @0x%x: %d of 256000 pixels set -> %s" % (scr, ink, pngf))
    except Exception as e:
        note("screen dump failed: %s" % e)
    for name, addr, n in (("boot_stage TT 0x3F00040", 0x3F00040, 4),
                          ("TT control 0x3F00400", 0x3F00400, 8),
                          ("world marks 0x3F10", 0x3F10, 8),
                          ("memctrl 0x424", 0x424, 2),
                          ("ST canaries 0x10000", 0x10000, 2),
                          ("kernel text 0x20020", 0x20020, 8)):
        txt = h.read_mem(hex(addr), str(n), settle=1.0)
        dump = [l for l in txt.splitlines() if re.match(r"^[0-9A-Fa-f]{8}:", l)]
        note("%-26s %s" % (name, dump[0] if dump else "(no output)"))
    try:
        h._capture.flush(); start = h.capture_path.stat().st_size
        h.cmd("hatari-debug r", delay=1.5); h._capture.flush()
        with open(h.capture_path, errors="replace") as fh:
            fh.seek(start)
            regs = [l for l in fh.read().splitlines() if not l.startswith("VOFA")]
        note(""); note("== registers =="); lines.extend(regs[:12]); print("\n".join(regs[:12]))
    except Exception as e:
        note("registers: %s" % e)
except Exception:
    note("PROBE ERROR:\n" + traceback.format_exc())
finally:
    if h is not None:
        try:
            note("rc %s" % h.close())
        except Exception as e:
            note("close: %s" % e)
    try:
        tr = Path(TRACE).read_text(errors="replace").splitlines()
    except OSError as e:
        tr = []; note("(no trace file: %s)" % e)
    note(""); note("== trace: %d lines ==" % len(tr))
    cfg = [l for l in tr if "memory config ff8001" in l]
    note("$ffff8001 config writes: %d" % len(cfg)); lines.extend(cfg[:10])
    world = [l for l in tr if WORLD_PC.search(l)]
    note(""); note("== lines with PC in the world image: %d ==" % len(world))
    io = Counter()
    for l in world:
        m = re.search(r"IO write\.(\w) \$([0-9a-f]{8})", l)
        if m: io[m.group(2)] += 1
    note("world I/O writes by address (count): " + ", ".join("%s:%d" % kv for kv in io.most_common(30)))
    note("first 40 world lines:"); lines.extend(world[:40])
    exc = [l for l in tr if "cpu exception" in l]
    note(""); note("== cpu exceptions: %d (first 20) ==" % len(exc)); lines.extend(exc[:20])
    try:
        lo = Path(P + "/work/%s.log.out" % TAG).read_text(errors="replace").splitlines()
        i = max([k for k, l in enumerate(lo) if l.startswith("> r")] or [len(lo)])
        lines.append(""); lines.append("== registers (log.out) ==")
        lines.extend(lo[i:i + 12])
    except OSError:
        pass
    OUT.write_text("\n".join(lines) + "\n")
    print("\nWynik: %s" % OUT)
