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
# Okno efektu: X to skrajne 16 px paska tytulu.  160x116 stoi na (320,242),
# 320x216 (PLASMA/TUNNEL) na (240,192) - pozycje liczy app_main z GFX_VIDEO_MODE.
CLOSE_X, CLOSE_Y = 472, 250
EXPECTED = ["ENTER", "GFX", "GUI", "KEYS", "MODE", "WINDOW", "TITLE",
            "CONTENT", "BLIT8", "READY"]
ROWS = {"FLAMES": 147, "PLASMA": 165, "ROTOZOOM": 183, "SCALER": 201,
        "SYSINFO": 219, "TUNNEL": 237, "WOBBLE": 255, "ZZPROBE": 273}
# (nazwa, wiersz w file window, x/y X-gadgetu okna)
EFFECTS = [("FLAMES", 147, 472, 250), ("PLASMA", 165, 552, 200),
           ("ROTOZOOM", 183, 472, 250), ("SCALER", 201, 472, 250),
           ("TUNNEL", 237, 552, 200), ("WOBBLE", 255, 472, 250)]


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


DEMOS_ICON = (278, 62)        # DESKTOP.CFG: DEMOS=2,0, siatka 100x68 od (28,28)


def open_demos(s, boot_hash, tries=3):
    """Otwórz ikonę DEMOS i SPRAWDŹ zrzutem, że folder się otworzył.

    Pojedyncze zdarzenie bywa gubione: raz Enter przychodził przed
    przetworzeniem release myszy (sel_icon=-1), raz klawisz trafiał, zanim
    pulpit przejął klawiaturę po boocie.  Dlatego klik+Enter w pętli z
    weryfikacją zrzutu zamiast jednej próby."""
    win = None
    for _ in range(tries):
        s.inject(DEMOS_ICON[0], DEMOS_ICON[1], 1)
        s.inject(DEMOS_ICON[0], DEMOS_ICON[1], 0)
        time.sleep(0.7)
        s.key(0x1c)                       # Enter: icon_activate(zaznaczona)
        time.sleep(1.2)
        win = s.shot("demos-filewin")
        if win[1] != boot_hash:
            return win
    return win


def open_last_icon(s):
    """Wybierz OSTATNIA ikone pulpitu strzalka w lewo i uruchom Enterem.

    Pewniejsze niz klik+Enter: jedno zbocze klawisza nie zalezy od tego, czy
    pulpit zdazyl przetworzyc release myszy przed Enterem (raz na kilka bootow
    Enter przychodzil ze starym sel_icon=-1 i zamiast folderu nic sie nie
    dzialo).  Ostatnia ikona to DEMOS (w LAUNCH.CFG jest na koncu)."""
    s.key(0x4b)                 # Left: sel_icon = icon_count-1 (DEMOS)
    time.sleep(0.3)
    s.key(0x1c)                 # Enter: icon_activate(sel_icon)


def close_window(s, x=CLOSE_X, y=CLOSE_Y, timeout=8.0):
    """X w pasku tytułu -> WCLS -> app_main kończy się, jądro woła
    kernel_user_end (kdbg_end_pid/status).  Zwraca status wyjścia albo None."""
    before = rd(s, "kdbg_end_pid")
    # Klik w X bywa zgubiony (mysz/klawiatura po zamknieciu poprzedniego okna),
    # wiec probujemy do trzech razy, kazde podejscie z wlasnym terminem.
    for _ in range(3):
        s.inject(x, y, 1)
        s.inject(x, y, 0)
        deadline = time.time() + 3.0
        while time.time() < deadline:
            pid = rd(s, "kdbg_end_pid")
            if pid != before:
                return rd(s, "kdbg_end_status")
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
        uf_boot = rd(s, "kdbg_uf_count")
        blit_boot = rd(s, "kdbg_blit8_calls")
        pal_boot = rd(s, "kdbg_palette_calls")

        win = open_demos(s, boot[1])        # DEMOS -> file window
        check("file window DEMOS", win[1] != boot[1],
              "zrzut demos-filewin.png")

        # --- wszystkie sześć efektów z file window ------------------------
        for name, row, cx, cy in EFFECTS:
            b0 = rd(s, "kdbg_blit8_calls")
            p0 = rd(s, "kdbg_palette_calls")
            u0 = rd(s, "kdbg_uf_count")
            t0 = time.time()
            open_row(s, FB_X, row)
            # Każdy efekt robi BLIT8 przed animacją; PLASMA/TUNNEL najpierw
            # oddają czarną klatkę (okno od razu), a wzór liczą chwilę dłużej.
            deadline = t0 + 10.0
            while time.time() < deadline and rd(s, "kdbg_blit8_calls") <= b0:
                time.sleep(0.2)
            first = time.time() - t0
            deadline = time.time() + 10.0
            while time.time() < deadline and rd(s, "kdbg_palette_calls") <= p0:
                time.sleep(0.2)
            anim = time.time() - t0
            time.sleep(0.6)                   # niech paleta kilka razy drgnie
            shot = s.shot("demos-%s" % name.lower())
            b1 = rd(s, "kdbg_blit8_calls")
            p1 = rd(s, "kdbg_palette_calls")
            u1 = rd(s, "kdbg_uf_count")
            check("%s: BLIT8" % name, b1 > b0,
                  "%s -> %s (okno po %.1f s)" % (b0, b1, first))
            check("%s: PALETTE" % name, p1 > p0,
                  "%s -> %s (animacja po %.1f s)" % (p0, p1, anim))
            check("%s: bez wyjatku CPU" % name, u1 == u0, "kdbg_uf_count %s" % u1)
            check("%s: okno widoczne" % name, shot[1] != win[1],
                  "zrzut demos-%s.png" % name.lower())
            status = close_window(s, cx, cy)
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
        uf2 = rd(s, "kdbg_uf_count")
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
