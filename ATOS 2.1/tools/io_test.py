#!/usr/bin/env python3
"""Odczyt porcjami (punkt 3).  PRIOTEST IO: proces G liczy najdluzsza przerwe
bez procesora, rodzic czyta jednym READ 1 MB.  Najpierw linia bazowa
(kdbg_io_disable=1: caly odczyt naraz, IOB.TXT), potem odczyt porcjami (IO.TXT).
060+Radeon i 030+ET4000.  Wynik: work/IO-TEST.TXT"""
import os, shutil, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)
def word(sym, name):
    return int.from_bytes(atosctl.read_mem(sym, name, 4), "big")
def extract(name):
    dst = "/tmp/io_" + name
    if os.path.exists(dst): os.unlink(dst)
    subprocess.run([sys.executable, os.path.join(HERE, "extract_file.py"), R.IMG, name, dst],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return open(dst, errors="replace").read().strip() if os.path.exists(dst) else ""
def ms(v): return v * 1000.0 / 12288.0

def run(sym):
    a = sym["kdbg_test_spawn"]; d = sym["kdbg_io_disable"]
    atosctl.send(["hatari-debug w $%x 00 00 00 01" % d, "hatari-debug w $%x 0 0 0 11" % a, "sleep 4"])
    b = atosctl.read_mem(sym, "kdbg_proc_states", 128)
    st = [int.from_bytes(b[i:i+4], "big") for i in range(0, 128, 4)]
    log("  po 4 s: procesy " + " ".join("%d:%d/%d" % (i, v >> 8, v & 0xff) for i, v in enumerate(st) if v) + "  hook=%d" % word(sym, "kdbg_test_spawn"))
    time.sleep(26)
    atosctl.send(["hatari-debug w $%x 00 00 00 00" % d, "hatari-debug w $%x 0 0 0 10" % a, "sleep 30"])
    log("  blad procesu: count=%d pid=%d vector=%d pc=%08x" % (word(sym, "kdbg_uf_count"), word(sym, "kdbg_uf_pid"), word(sym, "kdbg_uf_vector"), word(sym, "kdbg_uf_pc")))
    b = atosctl.read_mem(sym, "kdbg_proc_states", 128)
    st = [int.from_bytes(b[i:i+4], "big") for i in range(0, 128, 4)]
    log("  procesy: " + " ".join("%d:%d/%d" % (i, v >> 8, v & 0xff) for i, v in enumerate(st) if v))
    log("  porcje: zaparkowane=%d porcji=%d zakonczone=%d" % (word(sym, "kdbg_io_parked"), word(sym, "kdbg_io_chunks"), word(sym, "kdbg_io_done")))

def check(tag):
    ok = True
    for name, label in (("IOB.TXT", "caly odczyt naraz"), ("IO.TXT", "odczyt porcjami")):
        t = extract(name); log("  %-18s %s" % (label + ":", t or "(brak)"))
        try:
            w = t.split(); log("     -> %d bajtow w %.0f ms, najdluzsza przerwa innego procesu %.0f ms" % (int(w[1]), ms(int(w[3])), ms(int(w[5]))))
            RES.setdefault(tag, {})[name] = (int(w[1]), ms(int(w[3])), ms(int(w[5])))
        except Exception:
            ok = False
    try:
        b, c = RES[tag]["IOB.TXT"], RES[tag]["IO.TXT"]
        ok = ok and c[0] == b[0] == 1024 * 1024 and c[2] < b[2] / 3
    except Exception:
        ok = False
    log("  -> " + ("PASS" if ok else "FAIL")); return ok
RES = {}

if __name__ == "__main__":
    src = os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img")
    sym = atosctl.load_symbols(); ok = []
    log("== 060 + Radeon 9000")
    shutil.copyfile(src, R.IMG)
    p, stop = R.start(R.aramis_args(R.BIOS))
    try:
        if atos_dev.wait_desktop(sym, timeout=200): run(sym)
    finally:
        R.finish(p, stop)
    ok.append(check("060"))
    if os.environ.get("ONLY060"):
        open(os.path.join(atosctl.WORK, "IO-TEST.TXT"), "w").write("\n".join(out) + "\n"); sys.exit(0)
    log("== 030 + ET4000")
    shutil.copyfile(src, R.IMG); atos_dev.IMG = R.IMG
    p = atos_dev.start_hatari(window=False, rom=R.BIOS, cpulevel=3)
    stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    try:
        if atos_dev.wait_desktop(sym, timeout=200): run(sym)
    finally:
        R.finish(p, stop)
    ok.append(check("030"))
    log("WYNIK: " + ("PASS" if all(ok) else "FAIL"))
    open(os.path.join(atosctl.WORK, "IO-TEST.TXT"), "w").write("\n".join(out) + "\n")
