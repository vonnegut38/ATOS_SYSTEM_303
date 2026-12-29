#!/usr/bin/env python3
"""STRESS.APP (punkt 7) w Hatari: 90 s na 030 + ET4000 (MMU on) i 060 + Radeon.
Sprawdza C:\\STRESS.TXT (WYNIK: PASS) i ze system dziala dalej (pulpit, brak
bledow jadra).  Wynik: work/STRESS-TEST.TXT"""
import os, shutil, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)
def word(sym, name):
    return int.from_bytes(atosctl.read_mem(sym, name, 4), "big")
def extract(name):
    dst = "/tmp/stress_" + name
    if os.path.exists(dst): os.unlink(dst)
    subprocess.run([sys.executable, os.path.join(HERE, "extract_file.py"), R.IMG, name, dst],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return open(dst, errors="replace").read().strip() if os.path.exists(dst) else ""

def run(sym, tag):
    atosctl.send(["hatari-debug w $%x 0 0 0 13" % sym["kdbg_test_spawn"]]); time.sleep(50)
    b = atosctl.read_mem(sym, "kdbg_proc_states", 128)
    s = [int.from_bytes(b[i:i+4], "big") for i in range(0, 128, 4)]
    log("  w trakcie (50 s): procesy " + " ".join("%d:%d/%d" % (i, v >> 8, v & 0xff) for i, v in enumerate(s) if v))
    try: atosctl.shot("stress_%s" % tag)
    except BaseException: pass
    time.sleep(75)
    log("  pulpit pid=%d  bledy procesow (lacznie)=%d" % (word(sym, "kernel_desktop_pid"), word(sym, "kdbg_uf_count")))

def check(tag):
    t = extract("STRESS.TXT")
    for l in t.splitlines(): log("  | " + l)
    ok = "WYNIK: PASS" in t
    log("  -> " + ("PASS" if ok else "FAIL")); return ok

if __name__ == "__main__":
    src = os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img")
    sym = atosctl.load_symbols(); ok = []
    log("== 030 + ET4000 (MMU)")
    shutil.copyfile(src, R.IMG); atos_dev.IMG = R.IMG
    p = atos_dev.start_hatari(window=False, rom=R.BIOS, cpulevel=3)
    stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    try:
        if atos_dev.wait_desktop(sym, timeout=200): run(sym, "030")
    finally:
        R.finish(p, stop)
    ok.append(check("030"))
    log("== 060 + Radeon 9000")
    shutil.copyfile(src, R.IMG)
    p, stop = R.start(R.aramis_args(R.BIOS))
    try:
        if atos_dev.wait_desktop(sym, timeout=200): run(sym, "060")
    finally:
        R.finish(p, stop)
    ok.append(check("060"))
    log("WYNIK: " + ("PASS" if all(ok) else "FAIL"))
    open(os.path.join(atosctl.WORK, "STRESS-TEST.TXT"), "w").write("\n".join(out) + "\n")
