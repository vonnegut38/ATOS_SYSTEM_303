#!/usr/bin/env python3
"""Kilka programow TOS naraz (punkt 2): 030+ET4000 (persona TOS dziala do 030).
TOSCOUNT z \\TOS\\COUNT1 (swiat TOS / EmuTOS), po chwili drugi z \\TOS\\COUNT2
(swiat zajety -> persona).  Oba licza ~20 s i zapisuja CNTA.TXT ze START/END;
nakladajace sie przedzialy = dzialaly naraz.  Wynik: work/TOS-MULTI.TXT"""
import os, shutil, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)
def word(sym, name, signed=False):
    return int.from_bytes(atosctl.read_mem(sym, name, 4), "big", signed=signed)
def wins(sym):
    try:
        u = atosctl.ui(sym)
        return [(w["title"], w["owner"]) for w in u["windows"] if w["flags"] & 1]
    except SystemExit as e:
        return str(e)
def extract(path):
    dst = "/tmp/" + path.replace("/", "_")
    if os.path.exists(dst): os.unlink(dst)
    subprocess.run([sys.executable, os.path.join(HERE, "extract_file.py"), R.IMG, path, dst],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return open(dst, errors="replace").read().strip() if os.path.exists(dst) else ""

BOTH = [False]
if __name__ == "__main__":
    src = os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img")
    sym = atosctl.load_symbols()
    log("== 030 + ET4000: dwa programy TOS")
    shutil.copyfile(src, R.IMG); atos_dev.IMG = R.IMG
    p = atos_dev.start_hatari(window=False, rom=R.BIOS, cpulevel=3)
    stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    try:
        if atos_dev.wait_desktop(sym, timeout=200):
            a = sym["kdbg_test_spawn"]
            atosctl.send(["hatari-debug w $%x 00 00 00 08" % a, "sleep 10"])
            log("  1. COUNT1: rc=%d  okna=%s" % (int.from_bytes(atosctl.read_mem(sym, "kdbg_tos_start_rc", 4), "big", signed=True), wins(sym)))
            R.shot("tosmulti_1")
            atosctl.send(["hatari-debug w $%x 00 00 00 09" % a, "sleep 6"])
            b = atosctl.read_mem(sym, "kdbg_tos_start_rc", 8)
            w2 = wins(sym)
            log("  2. COUNT2: rc=%d  do persony=%d  okna=%s" % (int.from_bytes(b[4:8], "big", signed=True),
                word(sym, "kdbg_tos_second_persona"), w2))
            BOTH[0] = isinstance(w2, list) and sum(1 for t, o in w2 if t.upper().startswith("TOSCOUNT")) >= 2
            R.shot("tosmulti_2")
            time.sleep(8); R.shot("tosmulti_3")
            log("  persona: wynik=%d  yields=%d  okna=%s" % (word(sym, "kernel_tos_async_result", True), word(sym, "kernel_tos_async_yields"), wins(sym)))
            time.sleep(20)
            log("  koniec: okna=%s" % wins(sym))
            b = atosctl.read_mem(sym, "kdbg_tos_create_path", 64)
            log("  persona Fcreate: n=%d rc=%d path=%s" % (word(sym, "kdbg_tos_create_n"), word(sym, "kdbg_tos_create_rc", True), b.split(b"\0")[0].decode("latin-1")))
        else:
            log("  pulpit: NIE")
    finally:
        R.finish(p, stop)
    c1 = extract("TOS/COUNT1/CNTA.TXT"); c2 = extract("TOS/COUNT2/CNTA.TXT")
    if not c2:
        c2 = extract("CNTA.TXT")     # persona: wzgledna sciezka -> katalog glowny
        if c2: log("  (persona zapisala CNTA.TXT w katalogu glownym, nie w folderze programu)")
    log("  COUNT1: " + (c1 or "(brak)")); log("  COUNT2: " + (c2 or "(brak)"))
    ok = False
    try:
        w1, w2 = c1.split(), c2.split()
        d1, d2 = int(w1[4]) - int(w1[2]), int(w2[4]) - int(w2[2])
        ok = BOTH[0] and int(w1[6]) > 0 and int(w2[6]) > 0 and d1 >= 18 and d2 >= 18
        log("  oba okna naraz: %s; czas pracy %d s i %d s; liczniki %s i %s" % (
            "TAK" if BOTH[0] else "NIE", d1, d2, w1[6], w2[6]))
    except Exception:
        pass
    log("WYNIK: " + ("PASS" if ok else "FAIL"))
    open(os.path.join(atosctl.WORK, "TOS-MULTI.TXT"), "w").write("\n".join(out) + "\n")
