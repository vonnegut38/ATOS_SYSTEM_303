#!/usr/bin/env python3
r"""DEMOS + TOS: paleta 236..251 nie może przemalowywać okna programu TOS.

Scenariusz (800x600):
  1. boot, ikona DEMOS -> file window, PLASMA.APP z \DEMOS (czeka na animację),
  2. file window zamknięty X-em, ikona SYSTOS -> \\SYSTEM\\TEST\\SYSINFO.PRG
     (program TOS w oknie, na wierzchu),
  3. okno TOS zasłania PLASMĘ => WM wysyła WVIS 0, a PLASMA woła
     restore_palette() (zera w 236..251).

Bez zabezpieczenia w jądarze te zera kasują paletę okna TOS (okno czarne).
Test mierzy udział nie-czarnych pikseli w kliencie okna TOS (640x400).

Użycie: python3 test-demos-tos-palette.py [--keep]
"""
import importlib.util
import os
import subprocess
import sys
import time

DEMO = "/Users/xxx/Documents/Deepseek_test/display-demo"
REAL = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
BASE = DEMO + "/demo-manual.img"
IMG = DEMO + "/demo-tospal.img"

sys.path.insert(0, DEMO)
import stress_atos as st
st.IMG = IMG
# Helpery (open_demos) z testu startu; jego import ustawia st.IMG na swoj
# obraz, wiec po nim przywracamy nasz.
spec = importlib.util.spec_from_file_location("dstart", DEMO + "/test-demos-start.py")
dstart = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dstart)
st.IMG = IMG

DESKTOP = open(DEMO + "/desktop-cfg-wzor.txt").read()
if "DEMOS=" not in DESKTOP:
    DESKTOP += "DEMOS=2,0\n"
LAUNCH = """; test: DEMOS + program TOS
COMMANDER=\\SYSTEM\\APP\\AC.APP
SYSINFO=\\SYSTEM\\APP\\SYSINFO.APP
PLASMA=\\SYSTEM\\APP\\PLASMA.APP
SYSTOS=\\SYSTEM\\TEST\\SYSINFO.PRG
DEMOS=*D\\DEMOS
"""

FB_CLOSE = (516, 48)          # X file window (104,40) 420x300
SYSTOS_ICON = (78, 402)       # DESKTOP.CFG: SYSTOS=0,5, siatka 100x68 od (28,28)
PLASMA_ROW = (180, 165)       # \DEMOS: "..", FLAMES, PLASMA, ...
TOS_CLIENT = (80, 109, 720, 509)   # okno TOS 640x400 wysrodkowane, title 18 px
PLASMA_RECT = (240, 192, 560, 408) # okno PLASMA 320x216 wysrodkowane (na wierzchu)


def rd(s, name, tries=6):
    """rd32 potrafi zwrocic None (memdump nie zdazyl / log nie splukany).
    Ponawiamy zamiast wywalac sie na porownaniu z None."""
    for _ in range(tries):
        v = s.rd32(name)
        if v is not None:
            return v
        time.sleep(0.25)
    return 0

def sh(cmd):
    subprocess.run(cmd, check=True, capture_output=True)


def prepare():
    if os.path.exists(IMG):
        os.unlink(IMG)
    sh(["cp", "-c", BASE, IMG])
    for target, src in {
        r"\SYSTEM\KERNEL.SYS": REAL + "/build/system/KERNEL.SYS",
        r"\SYSTEM\GUI.APP": REAL + "/build/system/GUI.APP",
        r"\SYSTEM\GFX.APP": REAL + "/build/system/GFX.APP",
        r"\SYSTEM\ICONS.DAT": REAL + "/build/system/ICONS.DAT",
        r"\SYSTEM\APP\DESKTOP.APP": REAL + "/build/system/DESKTOP.APP",
        r"\SYSTEM\APP\SETTINGS.APP": REAL + "/build/system/SETTINGS.APP",
    }.items():
        sh(["python3", DEMO + "/install_file.py", IMG, target, src])
    sh(["python3", REAL + "/tools/install_demos.py", IMG,
        "--build", REAL + "/build/system", "--no-launch", "--no-desktop"])
    open("/tmp/tospal-d.cfg", "w").write(DESKTOP)
    sh(["python3", DEMO + "/install_file.py", IMG, r"\SYSTEM\DESKTOP.CFG",
        "/tmp/tospal-d.cfg"])
    open("/tmp/tospal-l.cfg", "w").write(LAUNCH)
    sh(["python3", DEMO + "/install_file.py", IMG, r"\SYSTEM\LAUNCH.CFG",
        "/tmp/tospal-l.cfg"])


def diff_fraction(path_a, path_b, rect, exclude=None):
    """Udział pikseli różniących się między dwoma zrzutami (co 2 px)."""
    from PIL import Image
    a = Image.open(path_a).convert("RGB").load()
    b = Image.open(path_b).convert("RGB").load()
    x0, y0, x1, y1 = rect
    total = diff = 0
    for y in range(y0, y1, 2):
        for x in range(x0, x1, 2):
            if exclude and exclude[0] <= x < exclude[2] and exclude[1] <= y < exclude[3]:
                continue
            total += 1
            if a[x, y] != b[x, y]:
                diff += 1
    return diff / float(total) if total else 0.0


def nonblack_fraction(path, rect):
    from PIL import Image
    im = Image.open(path).convert("RGB")
    px = im.load()
    x0, y0, x1, y1 = rect
    total = good = 0
    for y in range(y0, y1, 2):
        for x in range(x0, x1, 2):
            r, g, b = px[x, y]
            total += 1
            if max(r, g, b) > 24:
                good += 1
    return good / float(total) if total else 0.0


def main():
    keep = "--keep" in sys.argv
    prepare()
    s = st.Session()
    ok = False
    try:
        print("boot 76 s...", flush=True)
        time.sleep(76)
        boot = s.shot("tospal-boot")
        dstart.open_demos(s, boot[1])
        s.inject(PLASMA_ROW[0], PLASMA_ROW[1], 2)
        s.inject(PLASMA_ROW[0], PLASMA_ROW[1], 0)
        time.sleep(0.5); s.key(0x1c)
        deadline = time.time() + 15
        while time.time() < deadline and not rd(s, "kdbg_palette_calls"):
            time.sleep(0.25)
        print("PLASMA palette_calls=%s" % rd(s, "kdbg_palette_calls"), flush=True)

        s.inject(FB_CLOSE[0], FB_CLOSE[1], 1)      # zamknij file window
        s.inject(FB_CLOSE[0], FB_CLOSE[1], 0)
        time.sleep(0.8)
        s.inject(SYSTOS_ICON[0], SYSTOS_ICON[1], 1)  # zaznacz SYSTOS
        s.inject(SYSTOS_ICON[0], SYSTOS_ICON[1], 0)
        time.sleep(0.4); s.key(0x1c)                 # Enter = TOS RUN
        time.sleep(5.0)

        pal = rd(s, "kdbg_palette_calls")
        shot, h = s.shot("demos-tos-palette")
        time.sleep(2.0)
        shot2, h2 = s.shot("demos-tos-palette-b")
        pal2 = rd(s, "kdbg_palette_calls")
        frac = nonblack_fraction(shot, TOS_CLIENT)
        # Okno PLASMA stoi NAD oknem TOS (320x216 na srodku) - porownujemy
        # tylko odsłoniętą część klienta TOS.
        diff = diff_fraction(shot, shot2, TOS_CLIENT, PLASMA_RECT)
        print("TOS close: palette %s -> %s, nie-czarne %.1f%%, roznych px %.2f%%"
              % (pal, pal2, frac * 100, diff * 100), flush=True)
        ok_visible = frac >= 0.50
        ok_static = diff <= 0.01
        # PLASMA pod oknem TOS dostaje WVIS 0 i wstrzymuje animacje - to
        # oczekiwane; licznik jest tu informacyjny.
        print("[%s] okno TOS widoczne (%.1f%% >= 50%%)"
              % ("PASS" if ok_visible else "FAIL", frac * 100), flush=True)
        print("[%s] okno TOS nieruchome (%s -> %s, %.2f%% <= 1%%)"
              % ("PASS" if ok_static else "FAIL", pal, pal2, diff * 100), flush=True)
        ok = ok_visible and ok_static
        return 0 if ok else 1
    finally:
        s.close()
        if not keep and os.path.exists(IMG):
            os.unlink(IMG)


if __name__ == "__main__":
    sys.exit(main())
