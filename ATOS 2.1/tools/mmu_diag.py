#!/usr/bin/env python3
"""Diagnostyka MMU na 030 (Hatari --mmu on): start, 60 s, zrzut zmiennych."""
import os, shutil, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
def word(sym, n):
    try: return int.from_bytes(atosctl.read_mem(sym, n, 4), "big")
    except BaseException as e: return -1
src = os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img")
sym = atosctl.load_symbols()
TRACE = "/tmp/atos-mmu-trace.log"
os.environ.setdefault("HATARI_EXTRA", "--trace cpu_exception --trace-file " + TRACE)
shutil.copyfile(src, R.IMG); atos_dev.IMG = R.IMG
p = atos_dev.start_hatari(window=False, rom=R.BIOS, cpulevel=3)
stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
try:
    time.sleep(int(os.environ.get("WAIT", "60")))
    for n in ("kernel_desktop_pid", "kdbg_mmu_state", "kdbg_mmu_probe", "kdbg_mmu_builds", "kdbg_mmu_loads",
              "kdbg_mmu_leaves", "kdbg_mmu_nomem", "kdbg_mmu_bytes", "kdbg_uf_count", "kdbg_uf_pid",
              "kdbg_uf_vector", "kdbg_uf_pc", "kdbg_uf_a0", "kdbg_uf_image", "kdbg_uf_usp",
              "kernel_fault_vector", "kernel_fault_pc", "kernel_fault_sr", "kernel_fault_a0",
              "kdbg_end_pid", "kdbg_end_status", "kdbg_end_name", "kdbg_end_pc", "kdbg_end_image"):
        if n in sym: print("%-22s %08x" % (n, word(sym, n) & 0xffffffff), flush=True)
    b = atosctl.read_mem(sym, "kdbg_proc_states", 128)
    s = [int.from_bytes(b[i:i+4], "big") for i in range(0, 128, 4)]
    print("procesy: " + " ".join("%d:%d/%d" % (i, v >> 8, v & 0xff) for i, v in enumerate(s) if v), flush=True)
    try: atosctl.shot("mmu_diag030")
    except BaseException: pass
finally:
    R.finish(p, stop)
    try:
        d = open(TRACE, errors="replace").read().splitlines()
        open(os.path.join(atos_dev.ROOT, "work", "mmu-trace.log"), "w").write("\n".join(d[:400] + ["..."] + d[-400:]) + "\n")
        print("trace: %d linii" % len(d))
    except Exception as e: print("trace:", e)
