#!/usr/bin/env python3
"""DEMOS: pomiar FPS każdego efektu (bez zmian w kodzie efektów).

Wykorzystuje przygotowanie obrazu i helpery z test-demos-start.py (import
przez ścieżkę, bo nazwa pliku ma myślniki).  Czas mierzymy ZEGAREM JĄDRA
(kernel_timer_ticks, Timer C = 50 Hz), a nie czasem hosta - emulator nie
musi chodzić w czasie rzeczywistym.

FPS: PLASMA/TUNNEL animują paletę (jedna klatka = jeden PALETTE), pozostałe
wysyłają BLIT8 na każdą klatkę.

Do tego rozbicie kosztu klatki z liczników jądra (hires = 12288/s):
kdbg_total_cycles, kdbg_recompose_cycles, kdbg_deco_cycles, kdbg_cursor_cycles,
kdbg_flush_calls/area, kdbg_dmg_px, kdbg_blit_px.

Użycie: python3 test-demos-fps.py [--keep] [--only FLAMES,ROTOZOOM]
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


PERF = ["kdbg_total_cycles", "kdbg_recompose_cycles", "kdbg_deco_cycles",
        "kdbg_cursor_cycles", "kdbg_flush_calls", "kdbg_flush_area",
        "kdbg_flush_words", "kdbg_dmg_px", "kdbg_blit_px"]


def main():
    keep = "--keep" in sys.argv
    only = None
    if "--only" in sys.argv:
        only = set(sys.argv[sys.argv.index("--only") + 1].split(","))
    dstart.prepare()
    s = st.Session()
    rows = []
    try:
        print("boot 76 s...", flush=True)
        time.sleep(76)
        s.shot("fps-boot")
        boot = s.shot("fps-boot")
        dstart.open_demos(s, boot[1])
        for name, row, cx, cy in dstart.EFFECTS:
            if only and name not in only:
                continue
            b0 = rd(s, "kdbg_blit8_calls")
            dstart.open_row(s, dstart.FB_X, row)
            deadline = time.time() + 12
            while time.time() < deadline and rd(s, "kdbg_blit8_calls") <= b0:
                time.sleep(0.2)
            time.sleep(1.2)                     # rozbieg (wzór + pierwsze klatki)
            t0 = rd(s, "kernel_timer_ticks")
            c0 = {n: rd(s, n) for n in PERF}
            b1 = rd(s, "kdbg_blit8_calls")
            p1 = rd(s, "kdbg_palette_calls")
            time.sleep(SETTLE)
            t1 = rd(s, "kernel_timer_ticks")
            c1 = {n: rd(s, n) for n in PERF}
            b2 = rd(s, "kdbg_blit8_calls")
            p2 = rd(s, "kdbg_palette_calls")
            secs = (t1 - t0) / TICK_HZ
            use_pal = name in ("PLASMA", "TUNNEL")
            frames = (p2 - p1) if use_pal else (b2 - b1)
            fps = frames / secs if secs > 0 else 0.0
            rows.append((name, fps, frames, secs, rd(s, "kdbg_uf_count")))
            d = {n: (c1[n] - c0[n]) for n in PERF}
            per = lambda n: (d[n] / 12288.0 * 1000.0 / frames) if frames else 0.0
            print("%-9s %6.1f fps  (%d klatek / %.2f s, %s)  %.1f ms/klatke"
                  % (name, fps, frames, secs,
                     "PALETTE" if use_pal else "BLIT8", per("kdbg_total_cycles")),
                  flush=True)
            print("          recompose %.1f  deco %.1f  cursor %.1f ms; "
                  "flush %d wywolan, %.0f slow/klatke; dmg %.0f px, blit %.0f px"
                  % (per("kdbg_recompose_cycles"), per("kdbg_deco_cycles"),
                     per("kdbg_cursor_cycles"), d["kdbg_flush_calls"] // max(1, frames),
                     float(d["kdbg_flush_area"]) / max(1, frames),
                     float(d["kdbg_dmg_px"]) / max(1, frames),
                     float(d["kdbg_blit_px"]) / max(1, frames)), flush=True)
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
