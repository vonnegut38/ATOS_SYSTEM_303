#!/usr/bin/env python3
"""DEMOS: pomiar FPS każdego efektu (bez zmian w kodzie efektów).

Wykorzystuje przygotowanie obrazu i helpery z test-demos-start.py (import
przez ścieżkę, bo nazwa pliku ma myślniki).  Czas mierzymy ZEGAREM JĄDRA
(kernel_timer_ticks, Timer C = 50 Hz), a nie czasem hosta - emulator nie
musi chodzić w czasie rzeczywistym.

FPS: PLASMA/TUNNEL animują paletę (jedna klatka = jeden PALETTE), pozostałe
wysyłają BLIT8 na każdą klatkę.

Użycie: python3 test-demos-fps.py [--keep]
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
spec.loader.exec_module(dstart)   # main() jest pod if __name__, więc się nie uruchamia

TICK_HZ = 50.0                    # Timer C: 246 * /200 z 2,4576 MHz
SETTLE = 2.5                      # sekundy hosta na pomiar


def rd(s, name, tries=5):
    """rd32 bywa None przy pierwszym odczycie po boocie (log jeszcze nie
    splukany); ponawiamy zamiast wywalac sie na None."""
    for _ in range(tries):
        v = s.rd32(name)
        if v is not None:
            return v
        time.sleep(0.3)
    return 0


def main():
    keep = "--keep" in sys.argv
    dstart.prepare()
    s = st.Session()
    rows = []
    try:
        print("boot 76 s...", flush=True)
        time.sleep(76)
        s.shot("fps-boot")
        dstart.open_last_icon(s)
        time.sleep(1.6)
        for name, row, cx, cy in dstart.EFFECTS:
            b0 = rd(s, "kdbg_blit8_calls")
            dstart.open_row(s, dstart.FB_X, row)
            deadline = time.time() + 12
            while time.time() < deadline and rd(s, "kdbg_blit8_calls") <= b0:
                time.sleep(0.2)
            time.sleep(1.2)                     # rozbieg (wzór + pierwsze klatki)
            t0 = rd(s, "kernel_timer_ticks")
            b1 = rd(s, "kdbg_blit8_calls")
            p1 = rd(s, "kdbg_palette_calls")
            time.sleep(SETTLE)
            t1 = rd(s, "kernel_timer_ticks")
            b2 = rd(s, "kdbg_blit8_calls")
            p2 = rd(s, "kdbg_palette_calls")
            secs = (t1 - t0) / TICK_HZ
            use_pal = name in ("PLASMA", "TUNNEL")
            frames = (p2 - p1) if use_pal else (b2 - b1)
            fps = frames / secs if secs > 0 else 0.0
            rows.append((name, fps, frames, secs, rd(s, "kdbg_uf_count")))
            print("%-9s %6.1f fps  (%d klatek / %.2f s, %s)"
                  % (name, fps, frames, secs,
                     "PALETTE" if use_pal else "BLIT8"), flush=True)
            dstart.close_window(s, cx, cy)
            time.sleep(0.6)
    finally:
        s.close()
        if not keep and os.path.exists(dstart.IMG):
            os.unlink(dstart.IMG)
    print("\n%-9s %6s" % ("efekt", "fps"), flush=True)
    for name, fps, *_ in rows:
        print("%-9s %6.1f" % (name, fps), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
