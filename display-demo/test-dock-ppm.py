#!/usr/bin/env python3
r"""DOCK: menu PPM na prawej ikonie — MINIMIZE i CLOSE.

FLAMES nie ma skrótu na pasku (jest w \DEMOS), więc po uruchomieniu ląduje
po prawej stronie paska.  PPM na tej ikonie otwiera menu:
    APPLICATION
    FLAMES
    MINIMIZE
    CLOSE
    CANCEL

Test sprawdza liczniki jądra (`kdbg_dock_minimize`, `kdbg_dock_close`,
`kdbg_end_pid`) i to, że po MINIMIZE animacja staje, a po kliknięciu ikony
wraca (przywrócenie okna).

Użycie: python3 test-dock-ppm.py [--keep]
"""
import importlib.util
import os
import sys
import time

DEMO = "/Users/xxx/Documents/Deepseek_test/display-demo"
sys.path.insert(0, DEMO)
import stress_atos as st          # noqa: E402

spec = importlib.util.spec_from_file_location("dstart", DEMO + "/test-demos-start.py")
dstart = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dstart)

# Wiersze menu: tytuł 16 px, potem FLAMES, MINIMIZE, CLOSE, CANCEL (16 px każdy).
MINIMIZE_Y = 531
CLOSE_Y = 547
ICON_X, ICON_Y = 770, 586      # prawa ikona na otwartym pasku (800x600, DOCK_RIGHT_PAD=10)


def rd(s, name, tries=6):
    for _ in range(tries):
        v = s.rd32(name)
        if v is not None:
            return v
        time.sleep(0.2)
    return 0


def main():
    keep = "--keep" in sys.argv
    dstart.prepare()
    s = st.Session()
    ok = True
    try:
        print("boot 76 s...", flush=True)
        time.sleep(76)
        boot = s.shot("dppm-boot")
        dstart.open_demos(s, boot[1])
        dstart.open_row(s, dstart.FB_X, 147)          # FLAMES -> prawa ikona
        time.sleep(5)
        s.inject(20, 580, 1); s.inject(20, 580, 0)    # otwórz pasek
        time.sleep(1.0)

        # MINIMIZE
        s.inject(ICON_X, ICON_Y, 2); s.inject(ICON_X, ICON_Y, 0)
        time.sleep(1.0)
        p, _ = s.shot("dock-ppm-menu")
        b0 = rd(s, "kdbg_blit8_calls")
        s.inject(100, MINIMIZE_Y, 1); s.inject(100, MINIMIZE_Y, 0)
        time.sleep(1.4)
        mn = rd(s, "kdbg_dock_minimize")
        b1 = rd(s, "kdbg_blit8_calls")
        print("[%s] MINIMIZE: kdbg_dock_minimize=%d, blit %d -> %d"
              % ("PASS" if mn == 1 and b1 - b0 <= 4 else "FAIL", mn, b0, b1), flush=True)
        ok = ok and mn == 1 and b1 - b0 <= 4

        # przywrócenie kliknięciem ikony
        time.sleep(0.6)
        s.inject(ICON_X, ICON_Y, 1); s.inject(ICON_X, ICON_Y, 0)
        time.sleep(1.6)
        b2 = rd(s, "kdbg_blit8_calls")
        print("[%s] przywrócenie: blit %d -> %d"
              % ("PASS" if b2 > b1 + 2 else "FAIL", b1, b2), flush=True)
        ok = ok and b2 > b1 + 2

        # CLOSE
        s.inject(ICON_X, ICON_Y, 2); s.inject(ICON_X, ICON_Y, 0)
        time.sleep(1.0)
        s.shot("dock-ppm-menu2")
        p0 = rd(s, "kdbg_end_pid")
        s.inject(100, CLOSE_Y, 1); s.inject(100, CLOSE_Y, 0)
        time.sleep(1.6)
        cl = rd(s, "kdbg_dock_close")
        p1 = rd(s, "kdbg_end_pid")
        print("[%s] CLOSE: kdbg_dock_close=%d, end_pid %d -> %d"
              % ("PASS" if cl == 1 and p1 != p0 else "FAIL", cl, p0, p1), flush=True)
        ok = ok and cl == 1 and p1 != p0
        s.shot("dock-ppm-closed")
        return 0 if ok else 1
    finally:
        s.close()
        if not keep and os.path.exists(dstart.IMG):
            os.unlink(dstart.IMG)


if __name__ == "__main__":
    sys.exit(main())
