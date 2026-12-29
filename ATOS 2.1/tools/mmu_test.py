#!/usr/bin/env python3
"""Izolacja pamieci procesow (punkt 1).  PRIOTEST MMU: rodzic ma blok ALLOC ze
znacznikiem 11223344, kopia X probuje tam zapisac, kopia R odczytac.  Z ochrona
MMU obie gina (blad magistrali, -258), znacznik zostaje, a system dziala dalej.
030 + ET4000 (Hatari --mmu on) i 060 + Radeon z --mmu on (przy --mmu off
jadro wykrywa brak MMU i dziala bez ochrony - tak jak w regresji).
Wynik: work/MMU-TEST.TXT"""
import os, shutil, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)
def word(sym, name):
    return int.from_bytes(atosctl.read_mem(sym, name, 4), "big")
def extract(name):
    dst = "/tmp/mmu_" + name
    if os.path.exists(dst): os.unlink(dst)
    subprocess.run([sys.executable, os.path.join(HERE, "extract_file.py"), R.IMG, name, dst],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return open(dst, errors="replace").read().strip() if os.path.exists(dst) else ""
STATE = {0: "nie probowano", 1: "DZIALA", 2: "brak MMU / proba nieudana", 3: "wylaczona"}

def run(sym, tag):
    st = word(sym, "kdbg_mmu_state")
    log("  MMU: %s (proba %08x, TC %08x)" % (STATE.get(st, st), word(sym, "kdbg_mmu_probe"), word(sym, "kdbg_mmu_tc")))
    log("  drzewa: zbudowane=%d zaladowania=%d wyjscia=%d bez pamieci=%d bajty=%d" % tuple(
        word(sym, n) for n in ("kdbg_mmu_builds", "kdbg_mmu_loads", "kdbg_mmu_leaves", "kdbg_mmu_nomem", "kdbg_mmu_bytes")))
    uf0 = word(sym, "kdbg_uf_count")
    atosctl.send(["hatari-debug w $%x 0 0 0 12" % sym["kdbg_test_spawn"], "sleep 12"])
    uf = word(sym, "kdbg_uf_count")
    log("  bledy procesow: %d nowych, ostatni pid=%d wektor=%d pc=%08x" % (uf - uf0, word(sym, "kdbg_uf_pid"), word(sym, "kdbg_uf_vector"), word(sym, "kdbg_uf_pc")))
    b = atosctl.read_mem(sym, "kdbg_proc_states", 128)
    s = [int.from_bytes(b[i:i+4], "big") for i in range(0, 128, 4)]
    log("  procesy: " + " ".join("%d:%d/%d" % (i, v >> 8, v & 0xff) for i, v in enumerate(s) if v))
    log("  drzewa po tescie: zbudowane=%d zaladowania=%d wyjscia=%d" % tuple(
        word(sym, n) for n in ("kdbg_mmu_builds", "kdbg_mmu_loads", "kdbg_mmu_leaves")))
    try: atosctl.shot("mmu_%s" % tag)
    except Exception: pass
    return st, uf - uf0

def check(tag, st, kills):
    t = extract("MMU.TXT"); log("  MMU.TXT: " + (t or "(brak)"))
    ok = st == 1 and t.startswith("MARK 11223344 WRITE KILLED READ KILLED") and kills >= 2
    log("  -> " + ("PASS" if ok else "FAIL")); return ok

def boot060():
    args = R.aramis_args(R.BIOS)
    i = args.index("--mmu"); args[i + 1] = "on"
    return R.start(args)

if __name__ == "__main__":
    src = os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img")
    sym = atosctl.load_symbols(); ok = []
    if not os.environ.get("ONLY060"):
        log("== 030 + ET4000 (Hatari --mmu on)")
        shutil.copyfile(src, R.IMG); atos_dev.IMG = R.IMG
        p = atos_dev.start_hatari(window=False, rom=R.BIOS, cpulevel=3)
        stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
        st = kills = 0
        try:
            if atos_dev.wait_desktop(sym, timeout=200): st, kills = run(sym, "030")
        finally:
            R.finish(p, stop)
        ok.append(check("030", st, kills))
    log("== 060 + Radeon 9000 (Hatari --mmu on)")
    shutil.copyfile(src, R.IMG)
    p, stop = boot060(); st = kills = 0
    try:
        if atos_dev.wait_desktop(sym, timeout=300): st, kills = run(sym, "060")
    finally:
        R.finish(p, stop)
    ok.append(check("060", st, kills))
    log("WYNIK: " + ("PASS" if all(ok) else "FAIL"))
    open(os.path.join(atosctl.WORK, "MMU-TEST.TXT"), "w").write("\n".join(out) + "\n")
