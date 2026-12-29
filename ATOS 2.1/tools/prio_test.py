#!/usr/bin/env python3
"""Priorytety planisty (ABI 1.6): PRIOTEST.APP uruchamia 3 procesy liczace
(HIGH, NORMAL, LOW) na 5 s i zapisuje C:\\PRIOTEST.TXT.  Test na 060+Radeon
i 030+ET4000, w trakcie zrzut Task Managera.  Wynik: work/PRIO-TEST.TXT"""
import os, shutil, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)

def run(tag, sym):
    atosctl.send(["hatari-debug w $%x 00 00 00 02" % sym["kdbg_test_spawn"], "sleep 2"])
    atosctl.send(atosctl.click(sym, 430, 573) + ["sleep 3"])        # dock: Task Manager
    R.shot("prio_%s_taskmgr" % tag)
    time.sleep(10)

def result(tag):
    dst = "/tmp/priotest_%s.txt" % tag
    if os.path.exists(dst): os.unlink(dst)
    subprocess.run([sys.executable, os.path.join(HERE, "extract_file.py"), R.IMG, "PRIOTEST.TXT", dst],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    txt = open(dst, errors="replace").read().strip() if os.path.exists(dst) else "(brak pliku)"
    log("  wynik: " + txt)
    try:
        w = txt.split(); h, n, l = int(w[1]), int(w[3]), int(w[5])
        ok = h > n > l > 0
        log("  HIGH/NORMAL = %.2f, NORMAL/LOW = %.2f -> %s" % (h / n, n / l, "PASS" if ok else "FAIL"))
        return ok
    except Exception:
        log("  FAIL (nieczytelny wynik)"); return False

if __name__ == "__main__":
    src = os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img")
    sym = atosctl.load_symbols(); ok = []
    log("== 060 + Radeon 9000")
    shutil.copyfile(src, R.IMG)
    p, stop = R.start(R.aramis_args(R.BIOS))
    try:
        if atos_dev.wait_desktop(sym, timeout=200): run("060", sym)
    finally:
        R.finish(p, stop)
    ok.append(result("060"))
    log("== 030 + ET4000")
    shutil.copyfile(src, R.IMG); atos_dev.IMG = R.IMG
    p = atos_dev.start_hatari(window=False, rom=R.BIOS, cpulevel=3)
    stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    try:
        if atos_dev.wait_desktop(sym, timeout=200): run("030", sym)
    finally:
        R.finish(p, stop)
    ok.append(result("030"))
    log("WYNIK: " + ("PASS" if all(ok) else "FAIL"))
    open(os.path.join(atosctl.WORK, "PRIO-TEST.TXT"), "w").write("\n".join(out) + "\n")
