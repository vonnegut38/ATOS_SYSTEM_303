#!/usr/bin/env python3
"""TOSTICK: do the guest's timer hooks actually fire?

Boots the TOS=1 text profile, runs \\SYSTEM\\TEST\\TOSTICK.PRG and checks the
counters the program publishes at 0x860:

    0x860 magic "TIMR"   0x864 etv_timer calls   0x868 VBL queue calls
    0x86C etv handler (must be in the TPA)       0x870 old vector
    0x874 _hz_200 ticks elapsed                  0x878 run counter
    0x87C DONE 0x900D (or 0xBAAD timeout)        0x880 restore result

Expected: 400 units of _hz_200 (= 2 s, 400 1/200 s ticks), etv_timer ~100
calls and the VBL queue ~100 calls: TOS runs BOTH at 50 Hz (Tickcal = 20 ms),
while the first implementation called etv_timer four times per tick (200 Hz)
and made every program timer four times too fast.  Both handlers live in the
program's own TPA, which the old <0xC00000 range check rejected.
"""
import os, sys, time

sys.path.insert(0, "/Users/xxx/Documents/Deepseek_test/ATOS 2.1/atos2-tools")
from atos2_auto import Hatari

P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
HB = "/Users/xxx/Documents/Deepseek_test/atari-030-port/hatari-tf536"
IMG = os.environ.get("ATOS_IMG", P + "/work/atos-v10-clean.img")
OUT = "/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/tostick"
os.makedirs(OUT, exist_ok=True)

E = ["--machine", "megast", "--cpulevel", "3", "--cpuclock", "32",
     "--memsize", "4", "--ttram", "64", "--tf536", "on",
     "--graphics-card", "vofa", "--gfx-chip", "et4000", "--mono",
     "--ide-master", IMG]
for i in range(8):
    E += ["--acsi", "%d=none" % i]

h = Hatari(P, log=P + "/work/hatari-tostick.log", window=False, image=IMG,
           binary=HB, cfg=True, extra=E, render=True)
failures = []


def check(name, cond, detail=""):
    print(("PASS  " if cond else "FAIL  ") + name + ("  " + detail if detail else ""), flush=True)
    if not cond:
        failures.append(name)


def key(ch, d=0.14):
    h.keydown(ch, delay=d)
    time.sleep(0.04)
    h.keyup(ch, delay=d)


def submit(text, wait=1.0):
    for ch in text:
        key(ch)
    time.sleep(0.4)
    key("\r", 0.2)
    time.sleep(wait)


def console_text():
    lines = h.console_lines(rows=25)
    return "\n".join(lines) if lines else ""


try:
    booted = False
    for _ in range(45):
        time.sleep(2)
        if "ATOS 2.0" in console_text():
            booted = True
            break
    print("booted", booted, repr(console_text()[-300:]), flush=True)
    if not booted:
        time.sleep(15)

    raw = None
    wall = None
    for attempt in range(3):
        # Time from the Enter key, not from the start of typing: the harness
        # types at ~0.3 s per key and would otherwise be measured as guest time.
        submit("run \\SYSTEM\\TEST\\TOSTICK.PRG", wait=0.0)
        sent = time.time()
        deadline = time.time() + 40
        while time.time() < deadline:
            time.sleep(1.0)
            raw = h.read_bytes(0x860, 40, settle=0.8)
            if raw and len(raw) >= 32:
                magic = int.from_bytes(raw[0:4], "big")
                done = int.from_bytes(raw[28:32], "big")
                if magic == 0x54494D52 and done in (0x900D, 0xBAAD):
                    wall = time.time() - sent
                    break
        else:
            continue
        break
    print("screenshot", h.screenshot(OUT + "/tostick.png", settle=0.8), flush=True)
    print("wall time for a 2 s (400 _hz_200) wait: %s s" % ("%.2f" % wall if wall else "n/a"), flush=True)

    if not raw or len(raw) < 32:
        check("TOSTICK result readable", False, repr(raw))
        raise SystemExit(1)

    magic = int.from_bytes(raw[0:4], "big")
    etv = int.from_bytes(raw[4:8], "big")
    vbl = int.from_bytes(raw[8:12], "big")
    handler = int.from_bytes(raw[12:16], "big")
    oldv = int.from_bytes(raw[16:20], "big")
    elapsed = int.from_bytes(raw[20:24], "big")
    run_no = int.from_bytes(raw[24:28], "big")
    done = int.from_bytes(raw[28:32], "big")
    restored = int.from_bytes(raw[32:36], "big") if len(raw) >= 36 else None
    print("magic=%08X etv=%d vbl=%d handler=%08X old=%08X elapsed=%d run=%d done=%08X restored=%s"
          % (magic, etv, vbl, handler, oldv, elapsed, run_no, done, restored), flush=True)

    check("run happened", run_no >= 1, "run=%d" % run_no)
    check("no timeout (clock advanced)", done == 0x900D, "done=%08X" % done)
    check("handler installed in TPA (0x04000000+)",
          0x04000000 <= handler < 0x05000000, "handler=%08X" % handler)
    check("_hz_200 elapsed ~400", 250 <= elapsed <= 700, "elapsed=%d" % elapsed)
    # 200 Hz vs 50 Hz: etv should be ~4x vbl, and both close to the tick count.
    # TOS: etv_timer and the VBL queue both run at 50 Hz = one call per 4 units
    # of _hz_200, so ~elapsed/4 each (100 for a 400-unit wait).
    check("etv_timer called (~50 Hz)", elapsed // 8 <= etv <= elapsed // 2,
          "etv=%d elapsed=%d" % (etv, elapsed))
    check("VBL queue called (~50 Hz)", elapsed // 8 <= vbl <= elapsed // 2,
          "vbl=%d elapsed=%d" % (vbl, elapsed))
    check("etv/VBL ratio ~1", vbl > 0 and 0.5 <= (etv / vbl) <= 2.0,
          "ratio=%.2f" % (etv / vbl if vbl else 0))
    check("Setexc returned a restorable old handler", oldv != 0 and restored is not None,
          "old=%08X restored=%s" % (oldv, restored))
    # If _hz_200 ran fast (the ~17 h after 2 min report) the 400-unit wait would
    # finish in milliseconds; if it ran slow, far beyond the nominal 2 s.
    # 400 units = 2 s of TOS time.  The emulated 32 MHz machine runs below real
    # time here (frame conversion for screenshots is on), so the point is only
    # that the wait is seconds, not milliseconds (the "17 h after 2 min" fast
    # clock) and not infinite (a frozen _hz_200).
    check("400 _hz_200 units take seconds, not ms", wall is not None and 1.0 <= wall <= 40.0,
          "wall=%.2f s" % wall if wall else "wall=n/a")
finally:
    print("rc", h.close(), flush=True)

if failures:
    print("TOSTICK FAIL: %s" % ", ".join(failures), flush=True)
    sys.exit(1)
print("TOSTICK: PASS (etv_timer + VBL queue fire, handlers in TPA)", flush=True)
