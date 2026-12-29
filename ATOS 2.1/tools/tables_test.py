#!/usr/bin/env python3
"""Tablice jadra (punkt 4) + regresja priorytetow (punkt 6).
060+Radeon i 030+ET4000: kdbg_proc_slots (32 z TT-RAM), PRIOTEST MANY
(procesy / uslugi / skrzynka -> C:\\SLOTS.TXT, zrzut Task Managera), potem
PRIOTEST (priorytety -> C:\\PRIOTEST.TXT).  Wynik: work/TABLES-TEST.TXT"""
import os, shutil, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)

def word(sym, name):
    return int.from_bytes(atosctl.read_mem(sym, name, 4), "big")

def run(tag, sym):
    log("  miejsca na procesy: %d (tablica @%08x)" % (word(sym, "kdbg_proc_slots"), word(sym, "kdbg_proc_table")))
    log("  start: rel_clear=%d desk_ok=%d" % (word(sym, "kdbg_rel_clear"), word(sym, "kdbg_desk_rejok")))
    atosctl.send(["hatari-debug w $%x 00 00 00 %02x" % (sym["kdbg_test_spawn"], int(os.environ.get("MANYHOOK", "3"))), "sleep 3"])  # MANY: 24 procesy (4: 6)
    atosctl.send(atosctl.click(sym, 430, 573) + ["sleep 4"])        # dock: Task Manager
    log("  dock: uruchomienia=%d wynik=%d" % (word(sym, "kdbg_dock_launch"),
        int.from_bytes(atosctl.read_mem(sym, "kdbg_dock_rc", 4), "big", signed=True)))
    time.sleep(4)
    log("  ostatni blad procesu: count=%d pid=%d vector=%d pc=%08x" % (word(sym, "kdbg_uf_count"),
        word(sym, "kdbg_uf_pid"), word(sym, "kdbg_uf_vector"), word(sym, "kdbg_uf_pc")))
    u = atosctl.ui(sym)
    log("  okna: %s" % [w["title"] for w in u["windows"] if w["flags"] & 1])
    TASKMGR_OK[0] = any(w["title"].upper() == "PROCESSES" for w in u["windows"] if w["flags"] & 1)
    b = atosctl.read_mem(sym, "wm_window_req", 264)
    log("  wm_window_req (pid,uchwyt,set): %s" % [(int.from_bytes(b[k*44:k*44+4], "big"), int.from_bytes(b[k*44+4:k*44+6], "big"), b[k*44+14]) for k in range(6)])
    b = atosctl.read_mem(sym, "app_surface_used", 6); c = atosctl.read_mem(sym, "app_surface_pid", 24)
    log("  app_surface (used,pid): %s" % [(b[k], int.from_bytes(c[k*4:k*4+4], "big")) for k in range(6)])
    log("  wszystkie okna: %s" % [(w["title"], w["owner"], w["handle"], w["flags"], w["x"], w["y"], w["w"], w["h"]) for w in u["windows"]])
    log("  pulpit/klawiatura: rel_calls=%d rel_clear=%d desk_ok=%d rejp=%d rejk=%d rejd=%d" % tuple(
        word(sym, n) for n in ("kdbg_rel_calls", "kdbg_rel_clear", "kdbg_desk_rejok", "kdbg_desk_rejp", "kdbg_desk_rejk", "kdbg_desk_rejd")))
    log("  gui: kbpid=%d term=%d cur=%d" % (word(sym, "kdbg_kbpid"), word(sym, "kdbg_term"), word(sym, "kdbg_cur")))
    b = atosctl.read_mem(sym, "kdbg_proc_states", 128)
    st = [int.from_bytes(b[i:i+4], "big") for i in range(0, 128, 4)]
    log("  procesy (miejsce:pid/stan): " + " ".join("%d:%d/%d" % (i, v >> 8, v & 0xff) for i, v in enumerate(st) if v))
    R.shot("tables_%s_taskmgr" % tag)
    time.sleep(6)                                                   # dzieci "S" koncza sie po 8 s
    atosctl.send(atosctl.click(sym, 430, 573) + ["sleep 5"])        # dock: Task Manager jeszcze raz
    u = atosctl.ui(sym)
    log("  po zakonczeniu MANY okna: %s" % [w["title"] for w in u["windows"] if w["flags"] & 1])
    R.shot("tables_%s_taskmgr2" % tag)
    atosctl.send(["hatari-debug w $%x 00 00 00 02" % sym["kdbg_test_spawn"], "sleep 12"])

def extract(name, tag):
    dst = "/tmp/%s_%s.txt" % (name, tag)
    if os.path.exists(dst): os.unlink(dst)
    subprocess.run([sys.executable, os.path.join(HERE, "extract_file.py"), R.IMG, name + ".TXT", dst],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return open(dst, errors="replace").read().strip() if os.path.exists(dst) else "(brak pliku)"

TASKMGR_OK = [False]
def check(tag):
    s = extract("SLOTS", tag); p = extract("PRIOTEST", tag)
    log("  SLOTS.TXT:    " + s); log("  PRIOTEST.TXT: " + p)
    try:
        w = s.split(); procs, svc, mail = int(w[1]), int(w[3]), int(w[5])
        v = p.split(); h, n, l = int(v[1]), int(v[3]), int(v[5])
        ok = procs > 11 and svc > 8 and mail > 8 and h > n > l > 0 and TASKMGR_OK[0]
    except Exception:
        ok = False
    log("  -> " + ("PASS" if ok else "FAIL")); return ok

if __name__ == "__main__":
    src = os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img")
    sym = atosctl.load_symbols(); ok = []
    log("== 060 + Radeon 9000")
    shutil.copyfile(src, R.IMG)
    p, stop = R.start(R.aramis_args(R.BIOS))
    try:
        if atos_dev.wait_desktop(sym, timeout=200): run("060", sym)
        else: log("  pulpit: NIE")
    finally:
        R.finish(p, stop)
    ok.append(check("060"))
    if os.environ.get("ONLY060"):
        open(os.path.join(atosctl.WORK, "TABLES-TEST.TXT"), "w").write("\n".join(out) + "\n"); sys.exit(0)
    log("== 030 + ET4000")
    shutil.copyfile(src, R.IMG); atos_dev.IMG = R.IMG
    p = atos_dev.start_hatari(window=False, rom=R.BIOS, cpulevel=3)
    stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    try:
        if atos_dev.wait_desktop(sym, timeout=200): run("030", sym)
        else: log("  pulpit: NIE")
    finally:
        R.finish(p, stop)
    ok.append(check("030"))
    log("WYNIK: " + ("PASS" if all(ok) else "FAIL"))
    open(os.path.join(atosctl.WORK, "TABLES-TEST.TXT"), "w").write("\n".join(out) + "\n")
