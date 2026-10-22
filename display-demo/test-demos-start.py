#!/usr/bin/env python3
r"""DEMOS: start efektow z file window (regresja "STARTED, ale bez okna").

Przebieg na kopii obrazu (Hatari + cmd-fifo, bez udzialu uzytkownika):

  1. boot pulpitu 800x600 z ikona DEMOS (folder w LAUNCH.CFG),
  2. dwuklik ikony DEMOS -> file window listuje \DEMOS,
  3. dwuklik PLASMA.APP -> okno MUSI wstac: licznik BLIT8 i PALETTE rosnie,
     a licznik bledow procesu (kdbg_uf_count) zostaje bez zmian,
  4. X w pasku tytulu zamyka PLASMA, dwuklik ZZPROBE.APP (FXTRACE) -> po
     kazdym etapie startu zostawia \FXT0.TXT..\FXT9.TXT; sprawdzamy, ze
     doszedl do READY,
  5. dwuklik SYSINFO.APP z TEGO SAMEGO file window jako punkt odniesienia.

Blad, ktory ten test lapie: DEMO_*.APP linkowane bez app_math.o braly libgcc
__divsi3 z absolutnym `jsr 0x660`; proces ginal (Line 1010) tuz po utworzeniu
okna, wiec pulpit pokazywal "STARTED" i natychmiast zamykal okno.

Uzycie:  python3 test-demos-start.py [--keep]
"""
import hashlib
import os
import subprocess
import sys
import time

DEMO = "/Users/xxx/Documents/Deepseek_test/display-demo"
REAL = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
BASE = DEMO + "/demo-manual.img"          # obraz z \DEMOS, ikona i configami
IMG = DEMO + "/demo-demosfx.img"

sys.path.insert(0, DEMO)
import stress_atos as st
st.IMG = IMG

# 800x600, DEMOS w komorce (2,0) - ten sam uklad co folder-icon.png.
DESKTOP = """RES=800x600x8
THEME=0
TOSTA=0
TOSTT=0
FILEWIN=420x300
TRASHWIN=440x300
My Atari=0,0
TRASH=0,1
TERMINAL=0,2
COMMANDER=0,4
SYSINFO=0,3
TASKMGR=1,2
PLASMA=1,3
ARKANOID=1,4
FLASHBACK=1,5
SYSTOS=0,5
MODPLAY=1,0
PRE2=2,0
DEMOS=2,0
"""

LAUNCH = """; ATOS desktop launcher - one entry per line: LABEL=path
COMMANDER=\\SYSTEM\\APP\\AC.APP
SYSINFO=\\SYSTEM\\APP\\SYSINFO.APP
TASKMGR=\\SYSTEM\\APP\\TASKMGR.APP
PLASMA=\\SYSTEM\\APP\\PLASMA.APP
DEMOS=*D\\DEMOS
"""

# file window: fb_wx=104, fb_wy=40, title 16 px, rows from client y=64, 18 px each
# row 0 = "..", then alphabetical: FLAMES PLASMA ROTOZOOM SCALER SYSINFO TUNNEL
# WOBBLE ZZPROBE
FB_X = 180
# Okno efektu przy 800x600: ramka (320,242) 160x116 (klient 320,258..358);
# X to skrajne 16 px paska tytulu -> srodek (472,250).
CLOSE_X, CLOSE_Y = 472, 250
EXPECTED = ["ENTER", "GFX", "GUI", "KEYS", "MODE", "WINDOW", "TITLE",
            "CONTENT", "BLIT8", "READY"]
ROWS = {"FLAMES": 147, "PLASMA": 165, "ROTOZOOM": 183, "SCALER": 201,
        "SYSINFO": 219, "TUNNEL": 237, "WOBBLE": 255, "ZZPROBE": 273}
EFFECTS = [("FLAMES", 147), ("PLASMA", 165), ("ROTOZOOM", 183),
           ("SCALER", 201), ("TUNNEL", 237), ("WOBBLE", 255)]


def sh(cmd):
    subprocess.run(cmd, check=True, capture_output=True)


def prepare():
    if os.path.exists(IMG):
        os.unlink(IMG)
    sh(["cp", "-c", BASE, IMG])
    build = {
        r"\SYSTEM\KERNEL.SYS": REAL + "/build/system/KERNEL.SYS",
        r"\SYSTEM\GUI.APP": REAL + "/build/system/GUI.APP",
        r"\SYSTEM\GFX.APP": REAL + "/build/system/GFX.APP",
        r"\SYSTEM\ICONS.DAT": REAL + "/build/system/ICONS.DAT",
        r"\SYSTEM\APP\DESKTOP.APP": REAL + "/build/system/DESKTOP.APP",
        r"\SYSTEM\APP\SETTINGS.APP": REAL + "/build/system/SETTINGS.APP",
        r"\SYSTEM\APP\SYSINFO.APP": REAL + "/build/system/SYSINFO.APP",
        r"\DEMOS\SYSINFO.APP": REAL + "/build/system/SYSINFO.APP",
        r"\DEMOS\ZZPROBE.APP": REAL + "/build/system/FXTRACE.APP",
    }
    # Sześć efektów wgrywa produkcyjny instalator (katalog, wpisy, weryfikacja);
    # config pulpitu i tak nadpisujemy niżej własnym, 800x600.
    sh(["python3", REAL + "/tools/install_demos.py", IMG,
        "--build", REAL + "/build/system", "--no-launch", "--no-desktop"])
    for target, src in build.items():
        sh(["python3", DEMO + "/install_file.py", IMG, target, src])
    open("/tmp/demos-desk.cfg", "w").write(DESKTOP)
    sh(["python3", DEMO + "/install_file.py", IMG, r"\SYSTEM\DESKTOP.CFG",
        "/tmp/demos-desk.cfg"])
    open("/tmp/demos-launch.cfg", "w").write(LAUNCH)
    sh(["python3", DEMO + "/install_file.py", IMG, r"\SYSTEM\LAUNCH.CFG",
        "/tmp/demos-launch.cfg"])


def read_fxt(n):
    out = "/tmp/demos-fxt%d.txt" % n
    if os.path.exists(out):
        os.unlink(out)
    r = subprocess.run(["python3", REAL + "/tools/img_get.py", IMG,
                        "\\FXT%d.TXT" % n, out], capture_output=True, text=True)
    if r.returncode != 0:
        return None
    return open(out, "rb").read().decode("latin1").strip()


def open_icon(s, x, y):
    """Klik + Enter = icon_activate(zaznaczona). Bez dwukliku: DBL_TICKS liczy
    sie w czasie EMULOWANYM, wiec przy wiekszym ekranie dwa klikniecia potrafia
    wypasc poza okno dwukliku.  Enter jest deterministyczny."""
    s.inject(x, y, 1)
    s.inject(x, y, 0)
    time.sleep(0.35)
    s.key(0x1c)


def close_window(s, timeout=8.0):
    """X w pasku tytułu -> WCLS -> app_main kończy się, jądro woła
    kernel_user_end (kdbg_end_pid/status).  Zwraca status wyjścia albo None."""
    before = s.rd32("kdbg_end_pid")
    s.inject(CLOSE_X, CLOSE_Y, 1)
    s.inject(CLOSE_X, CLOSE_Y, 0)
    deadline = time.time() + timeout
    while time.time() < deadline:
        pid = s.rd32("kdbg_end_pid")
        if pid != before:
            return s.rd32("kdbg_end_status")
        time.sleep(0.25)
    return None


def open_row(s, x, y):
    """Prawy klik na wiersz file window = menu kontekstowe, pozycja 0 = OPEN,
    Enter = fb_activate(row).  Jedno zbocze przycisku, bez okna dwukliku."""
    s.inject(x, y, 2)
    s.inject(x, y, 0)
    time.sleep(0.45)
    s.key(0x1c)


def main():
    keep = "--keep" in sys.argv
    prepare()
    s = st.Session()
    results = []

    def check(name, ok, note=""):
        results.append((name, bool(ok), note))
        print("  [%-7s] %-28s %s" % ("PASS" if ok else "FAIL", name, note), flush=True)

    try:
        print("czekam 72 s na boot...", flush=True)
        time.sleep(72)
        boot = s.shot("demos-boot")
        uf_boot = s.rd32("kdbg_uf_count")
        blit_boot = s.rd32("kdbg_blit8_calls")
        pal_boot = s.rd32("kdbg_palette_calls")

        open_icon(s, 278, 62)               # ikona DEMOS -> file window
        time.sleep(1.5)
        win = s.shot("demos-filewin")
        check("file window DEMOS", win[1] != boot[1],
              "zrzut demos-filewin.png")

        # --- wszystkie sześć efektów z file window ------------------------
        for name, row in EFFECTS:
            b0 = s.rd32("kdbg_blit8_calls")
            p0 = s.rd32("kdbg_palette_calls")
            u0 = s.rd32("kdbg_uf_count")
            open_row(s, FB_X, row)
            time.sleep(2.0)
            shot = s.shot("demos-%s" % name.lower())
            b1 = s.rd32("kdbg_blit8_calls")
            p1 = s.rd32("kdbg_palette_calls")
            u1 = s.rd32("kdbg_uf_count")
            check("%s: BLIT8" % name, b1 > b0, "%s -> %s" % (b0, b1))
            check("%s: PALETTE" % name, p1 > p0, "%s -> %s" % (p0, p1))
            check("%s: bez wyjatku CPU" % name, u1 == u0, "kdbg_uf_count %s" % u1)
            check("%s: okno widoczne" % name, shot[1] != win[1],
                  "zrzut demos-%s.png" % name.lower())
            status = close_window(s)
            check("%s: zamkniete (WCLS)" % name, status == 0, "status %s" % status)
            time.sleep(0.8)

        # --- FXTRACE: etapy startu do \FXTn.TXT ----------------------------
        open_row(s, FB_X, ROWS["ZZPROBE"])
        # Kazdy SAVE to osobny zapis FAT (~1 s na sklonowanym obrazie), wiec
        # czekamy na ostatni etap zamiast na staly czas.
        deadline = time.time() + 40.0
        last = None
        while time.time() < deadline:
            stages = dict((n, read_fxt(n)) for n in range(10))
            values = [stages.get(n) for n in range(10)]
            if values == EXPECTED:
                break
            if values != last:
                last = values
                print("    etapy:", ["%d=%s" % (n, v) for n, v in
                                     enumerate(values) if v], flush=True)
            time.sleep(1.0)
        s.shot("demos-probe")
        stages = dict((n, read_fxt(n)) for n in range(10))
        got = ["%d=%s" % (n, stages[n]) for n in range(10) if stages.get(n)]
        check("FXTRACE: FXT0..FXT9", [stages.get(n) for n in range(10)] == EXPECTED,
              ", ".join(got))
        check("FXTRACE: doszedl do READY", stages.get(9) == "READY",
              "FXT9=%r" % stages.get(9))
        status = close_window(s)             # zamknij okno proby
        print("    FXTRACE close status:", status, flush=True)
        time.sleep(1.2)

        # --- SYSINFO z tego samego file window (odniesienie) --------------
        open_row(s, FB_X, ROWS["SYSINFO"])
        time.sleep(2.5)
        sysinfo = s.shot("demos-sysinfo")
        uf2 = s.rd32("kdbg_uf_count")
        check("SYSINFO: bez wyjatku CPU", uf2 == uf_boot, "kdbg_uf_count %s" % uf2)
        check("SYSINFO: okno inne niz pulpit", sysinfo[1] != boot[1],
              "zrzut demos-sysinfo.png")

        bad = [n for n, ok, _ in results if not ok]
        print("\n%d/%d PASS%s" % (len(results) - len(bad), len(results),
                                 "" if not bad else ", FAIL: " + ", ".join(bad)),
              flush=True)
        return 0 if not bad else 1
    finally:
        s.close()
        if not keep and os.path.exists(IMG):
            os.unlink(IMG)                   # 800 MB; zrzuty zostaja


if __name__ == "__main__":
    sys.exit(main())
