#!/usr/bin/env python3
r"""WM: kolor paska tytułu — aktywne okno jaśniejszy błękit, pozostałe szary.

Dwa okna aplikacji (PLASMA 320x216 i FLAMES 160x116, oba wyśrodkowane):
FLAMES jest na wierzchu, więc jego pasek ma być jasnoniebieski (paleta 18,
motyw CLASSIC: 0x04f), a pasek PLASMA i okna plików szary (paleta 14: 0x777).

Sprawdza też licznik jądra `kdbg_title_fill[]` (indeks koloru per okno) —
to on wykrył, że stary pasek nie był przemalowywany, bo chrom rysuje się
tylko w obszarze damage.

Użycie: python3 test-wm-title-colors.py [--keep]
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

BLUE = (0, 69, 255)      # 0x04f * 17 — aktywny pasek
GRAY = (117, 117, 117)   # 0x777 * 17 — nieaktywny pasek


def px(path, x, y):
    from PIL import Image
    return Image.open(path).convert("RGB").load()[x, y]


def main():
    keep = "--keep" in sys.argv
    dstart.prepare()
    s = st.Session()
    ok = True
    try:
        print("boot 76 s...", flush=True)
        time.sleep(76)
        boot = s.shot("wtc-boot")
        dstart.open_demos(s, boot[1])
        dstart.open_row(s, dstart.FB_X, 165)    # PLASMA (320x216) na (240,192)
        time.sleep(6)
        dstart.open_row(s, dstart.FB_X, 147)    # FLAMES (160x116) na (320,242)
        time.sleep(4)
        p, h = s.shot("wm-title-colors")
        active = px(p, 400, 250)                # pasek FLAMES
        inactive = px(p, 400, 200)              # pasek PLASMA
        print("FLAMES (aktywny)  %s" % (active,), flush=True)
        print("PLASMA (nieaktywny) %s" % (inactive,), flush=True)
        raw = s.memdump_bytes("kdbg_title_fill", 32)
        fills = [int.from_bytes(bytes(raw[i:i + 4]), "big") for i in range(0, 32, 4)] \
            if len(raw) >= 32 else []
        print("kdbg_title_fill =", fills, flush=True)
        ok_blue = active == BLUE
        ok_gray = inactive == GRAY
        print("[%s] aktywny pasek jasnoniebieski %s" % ("PASS" if ok_blue else "FAIL", active), flush=True)
        print("[%s] nieaktywny pasek szary %s" % ("PASS" if ok_gray else "FAIL", inactive), flush=True)
        ok = ok_blue and ok_gray
        return 0 if ok else 1
    finally:
        s.close()
        if not keep and os.path.exists(dstart.IMG):
            os.unlink(dstart.IMG)


if __name__ == "__main__":
    sys.exit(main())
