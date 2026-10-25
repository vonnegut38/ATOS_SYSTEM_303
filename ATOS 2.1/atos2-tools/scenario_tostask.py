#!/usr/bin/env python3
"""TOSTASK: launcher scenario - Mshrink yourself, then Pexec a child.

Runs \\SYSTEM\\TEST\\TOSTASK.PRG in the TOS=1 text profile.  The parent moves its
stack into its own BSS, shrinks its TPA to 32 KB and starts
\\SYSTEM\\TEST\\TOSARG.PRG with the Pascal tail " ARG ".

Checks (published by the programs, LONGs, big-endian):
  parent  0x8B0 magic "TASK"   0x8B4 Mshrink rc   0x8B8 Pexec rc
          0x8BC DONE 0x900D    0x8C0 own cmdline length   0x8C4 own cmdline
  child   0x888 run counter    0x88C DONE 0x900D
          0x894 cmdline length 0x898 cmdline text

What this proves:
  * Mshrink() really releases the TPA tail - before the fix tos_tpa_next stayed
    at the top, the child got zero bytes and Pexec returned -6;
  * Pexec() passes the caller's PASCAL tail verbatim into the child's basepage,
    instead of feeding the length byte to a C-string API;
  * Pexec() returns the child's Pterm() code;
  * a natively launched program gets the TOS form of the tail (" <args>"), and
    an empty one when there are no arguments.

The harness types slowly on purpose: at 0.14 s per key the emulated BIOS drops
characters and a mangled path makes the shell answer EFILNF (-2), which looks
exactly like a broken launcher.
"""
import os, re, subprocess, sys, time

sys.path.insert(0, "/Users/xxx/Documents/Deepseek_test/ATOS 2.1/atos2-tools")
from atos2_auto import Hatari

P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
HB = "/Users/xxx/Documents/Deepseek_test/atari-030-port/hatari-tf536"
IMG = os.environ.get("ATOS_IMG", P + "/work/atos-v10-clean.img")
OUT = "/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/tostask"
os.makedirs(OUT, exist_ok=True)
KEY_DELAY = 0.30

E = ["--machine", "megast", "--cpulevel", "3", "--cpuclock", "32",
     "--memsize", "4", "--ttram", "64", "--tf536", "on",
     "--graphics-card", "vofa", "--gfx-chip", "et4000", "--mono",
     "--ide-master", IMG]
for i in range(8):
    E += ["--acsi", "%d=none" % i]

h = Hatari(P, log=P + "/work/hatari-tostask.log", window=False, image=IMG,
           binary=HB, cfg=True, extra=E, render=True)
failures = []


def symbol(name):
    out = subprocess.run(["m68k-elf-nm", P + "/build/system/kernel.elf"],
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[2] == name:
            return int(p[0], 16)
    return None


def check(name, cond, detail=""):
    print(("PASS  " if cond else "FAIL  ") + name + ("  " + detail if detail else ""), flush=True)
    if not cond:
        failures.append(name)


def read(addr, count):
    for _ in range(3):
        b = h.read_bytes(addr, count, settle=0.9)
        if b:
            return b
    return b""


def submit(text):
    for ch in text:
        h.keydown(ch, delay=KEY_DELAY)
        time.sleep(0.05)
        h.keyup(ch, delay=KEY_DELAY)
    time.sleep(0.6)
    h.keydown("\r", delay=0.2)
    time.sleep(0.05)
    h.keyup("\r", delay=0.2)


def run_and_collect(command, child_runs_minimum, timeout=40):
    """Type the command and wait for the parent's DONE marker."""
    for attempt in range(3):
        submit(command)
        deadline = time.time() + timeout
        while time.time() < deadline:
            time.sleep(1.5)
            raw = read(0x888, 96)
            if raw and len(raw) >= 32:
                magic = int.from_bytes(raw[8:12], "big")
                done = int.from_bytes(raw[20:24], "big")
                child_runs = int.from_bytes(raw[0:4], "big")
                if magic == 0x5441534B and done == 0x900D and child_runs >= child_runs_minimum:
                    return raw
        print("  retry %d (no marker yet) last=%s" % (attempt + 1,
              (raw or b"").hex()), flush=True)
    return None


try:
    FAULTS = symbol("kdbg_tos_faults")
    LAST_RC = symbol("kdbg_tos_last_rc")
    # Fixed wait, no console polling: every console_lines() is a debugger
    # memdump, which stops the CPU for a moment, and polling through the boot
    # left the emulated keyboard dropping characters (a mangled path then looks
    # exactly like a broken launcher: EFILNF -2).  The console mirror is not
    # readable in this image anyway (its display is broken), so waiting blind is
    # both simpler and more reliable.
    time.sleep(100)

    print("run 1: no arguments", flush=True)
    raw = run_and_collect("run \\SYSTEM\\TEST\\TOSTASK.PRG", 1)
    print("screenshot", h.screenshot(OUT + "/tostask.png", settle=0.8), flush=True)
    if not raw:
        check("TOSTASK result readable", False, repr(raw))
        raise SystemExit(1)

    child_runs = int.from_bytes(raw[0:4], "big")
    child_done = int.from_bytes(raw[4:8], "big")
    shrink = int.from_bytes(raw[12:16], "big")
    pexec = int.from_bytes(raw[16:20], "big")
    own_len = int.from_bytes(raw[24:28], "big")
    own_tail = raw[28:44]
    child_len = int.from_bytes(raw[44:48], "big")
    child_tail = raw[48:64]
    faults = read(FAULTS, 4) if FAULTS else b"\x00\x00\x00\x00"
    last_rc = read(LAST_RC, 4) if LAST_RC else b""
    print("child_runs=%d child_done=%08X shrink=%d pexec=%d own_len=%d own=%r child_len=%d child=%r"
          % (child_runs, child_done, shrink, pexec, own_len, own_tail, child_len, child_tail), flush=True)

    check("Mshrink returned 0", shrink == 0, "shrink=%d" % shrink)
    check("child really ran", child_runs >= 1 and child_done == 0x900D,
          "runs=%d done=%08X" % (child_runs, child_done))
    check("Pexec returned the child's exit code 7", pexec == 7, "pexec=%d" % pexec)
    check("child saw the inherited Pascal tail", child_len == 5 and child_tail[:5] == b" ARG ",
          "len=%d tail=%r" % (child_len, child_tail))
    check("native launch with no args -> empty tail", own_len == 0, "own_len=%d" % own_len)
    check("no fault during the nested run", faults == b"\x00\x00\x00\x00", "faults=%s" % faults.hex())
    check("parent exited cleanly", last_rc == b"\x00\x00\x00\x00", "last_rc=%s" % last_rc.hex())

    print("run 2: with arguments AB", flush=True)
    raw2 = run_and_collect("run \\SYSTEM\\TEST\\TOSTASK.PRG AB", child_runs)
    if raw2 is None:
        check("second run (with args) completed", False)
    else:
        own_len2 = int.from_bytes(raw2[24:28], "big")
        own_tail2 = raw2[28:44]
        child_len2 = int.from_bytes(raw2[44:48], "big")
        print("own_len=%d own=%r child_len=%d" % (own_len2, own_tail2, child_len2), flush=True)
        check("shell arguments reach the basepage as ' <args>'",
              own_len2 == 3 and own_tail2[:3] == b" AB", "len=%d tail=%r" % (own_len2, own_tail2))
        check("nested Pexec tail unchanged by the parent's own args", child_len2 == 5,
              "child_len=%d" % child_len2)
finally:
    print("rc", h.close(), flush=True)

if failures:
    print("TOSTASK FAIL: %s" % ", ".join(failures), flush=True)
    sys.exit(1)
print("TOSTASK: PASS (Mshrink releases the TPA, Pexec runs a child with the Pascal tail)", flush=True)
