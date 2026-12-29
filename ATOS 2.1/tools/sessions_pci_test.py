#!/usr/bin/env python3
"""Sessions on a PCI card: Aramis 060 + Radeon 9000 (and 030 + ET4000 for
comparison).  Desktop up -> Shift+Alt+F10 (new session) -> screenshot ->
Shift+Alt+F10 (back) -> screenshot.  Report: work/SESSIONS-PCI.TXT"""
import os, shutil, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R

out = []
def log(s):
    print(s, flush=True); out.append(s)

def word(sym, name):
    return int.from_bytes(atosctl.read_mem(sym, name, 4), "big")

def hotkey():
    atosctl.send(["hatari-event keydown 42", "sleep 0.1", "hatari-event keydown 56", "sleep 0.1",
                  "hatari-event keydown 68", "sleep 0.2", "hatari-event keyup 68", "sleep 0.1",
                  "hatari-event keyup 56", "sleep 0.1", "hatari-event keyup 42", "sleep 3"])

def state(sym):
    v = word(sym, "kdbg_sess_state")
    return "wlaczone=%d maska=%d biezaca=%d" % (v >> 16, (v >> 8) & 0xff, (v & 0xff) + 1)

def walk(tag, sym):
    log("  start:            " + state(sym))
    R.shot("sess_%s_1_pulpit" % tag)
    a = sym["kdbg_sess_cmd"]
    atosctl.send(["hatari-debug w $%x 00 00 00 02" % a, "sleep 10"])
    log("  po Add Desk (2):  " + state(sym))
    R.shot("sess_%s_2_sesja2" % tag)
    hotkey()
    log("  po Shift+Alt+F10: " + state(sym))
    R.shot("sess_%s_3_powrot" % tag)
    hotkey()
    log("  po Shift+Alt+F10: " + state(sym))

if __name__ == "__main__":
    src = os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img")
    sym = atosctl.load_symbols()
    log("== 060 + Radeon 9000")
    shutil.copyfile(src, R.IMG)
    p, stop = R.start(R.aramis_args(R.BIOS))
    try:
        up = atos_dev.wait_desktop(sym, timeout=200); log("  pulpit: %s" % up)
        if up: walk("060", sym)
    finally:
        R.finish(p, stop)
    log("== 030 + ET4000")
    shutil.copyfile(src, R.IMG); atos_dev.IMG = R.IMG
    p = atos_dev.start_hatari(window=False, rom=R.BIOS, cpulevel=3)
    stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    try:
        up = atos_dev.wait_desktop(sym, timeout=200); log("  pulpit: %s" % up)
        if up: walk("030", sym)
    finally:
        R.finish(p, stop)
    open(os.path.join(atosctl.WORK, "SESSIONS-PCI.TXT"), "w").write("\n".join(out) + "\n")
