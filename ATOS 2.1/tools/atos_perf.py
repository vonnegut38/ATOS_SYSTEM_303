#!/usr/bin/env python3
r"""atos_perf - desktop performance test with budgets.

Run by `python3 tools/atos_dev.py --perf` (or by hand against a running
atos_dev with `python3 tools/atos_perf.py`).  Each step is one atosctl action;
its cost is read from atos_stats before and after:
    work = compositor time + application drawing time   (ms, Hatari 32 MHz)
A step FAILS when work exceeds its budget in tools/perf_budget.json; the
budgets have ~30 % headroom over the measured values of 2026-12-04 (after the
movem/cmpm fast paths), so a
FAIL means something really got slower.  Results: work/PERF.TXT.
"""
import json, os, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import atosctl  # noqa: E402

STEPS = [
    ("open TOS window",        "dbl TOS"),
    ("open My Atari",          "dbl MY ATARI"),
    ("raise TOS",              "title TOS"),
    ("raise My Atari",         "title MY ATARI"),
    ("raise TOS again",        "title TOS"),
    ("folder: into HWTEST",    "dbl HWTEST --in TOS"),
    ("folder: back (..)",      "dbl .. --in TOS"),
]

def run(sym=None):
    sym = sym or atosctl.load_symbols()
    budget = json.load(open(os.path.join(HERE, "perf_budget.json")))
    lines = ["TEST WYDAJNOSCI ATOS  (%s)" % time.strftime("%Y-%m-%d %H:%M"),
             "%-24s %9s %9s %9s %6s %9s  %s" % ("krok", "praca ms", "compose", "rysowanie", "skl.", "budzet", "wynik")]
    ok_all = True
    detail = ["", "SZCZEGOLY (czas ms; flush = wysylka na karte, chrome = ramki/tytuly)"]
    for name, action in STEPS:
        d = atosctl.measure(sym, action, settle=3.0)
        comp = atosctl.us(d["compose_t"]) / 1000
        draw = atosctl.us(d["batch_t"]) / 1000
        work = comp + draw
        b = budget.get(name)
        ok = b is None or work <= b
        ok_all &= ok
        lines.append("%-24s %9.1f %9.1f %9.1f %6d %9s  %s" % (name, work, comp, draw, d["composes"],
                     "-" if b is None else "%.0f" % b, "PASS" if ok else "FAIL"))
        print(lines[-1]); sys.stdout.flush()
        detail += atosctl.format_stats(d, name)
    shot, path = atosctl.shot("perf-end")
    atosctl.send(shot)
    lines.append("WYNIK: " + ("PASS" if ok_all else "FAIL"))
    out = os.path.join(atosctl.WORK, "PERF.TXT")
    open(out, "w").write("\n".join(lines + detail) + "\n")
    print("\n".join(lines[-1:]), "->", out)
    return 0 if ok_all else 1

if __name__ == "__main__":
    sys.exit(run())
