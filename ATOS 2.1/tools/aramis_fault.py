#!/usr/bin/env python3
"""Aramis 060 + PCI: start the release image, wait for the kernel fault and
dump kernel_fault_* plus the code around the faulting PC.  Report:
work/ARAMIS-FAULT.TXT."""
import os, re, shutil, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
ROOT = atos_dev.ROOT
NAMES = ["kernel_fault_vector", "kernel_fault_pc", "kernel_fault_sr", "kernel_fault_frame",
         "kernel_fault_a0", "kernel_fault_d0", "kernel_fault_usp", "kernel_fault_w4",
         "kernel_fault_w6", "kernel_fault_w8", "kernel_fault_w10", "kernel_fault_w12",
         "kernel_cpu_type"]

def dbg(cmd):
    n = len(open(atosctl.LOG, errors="replace").read())
    atosctl.send(["hatari-debug " + cmd, "sleep 0.5"])
    return open(atosctl.LOG, errors="replace").read()[n:]

if __name__ == "__main__":
    img = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "work", "ATOS21_beta3_IDE_ACSI.img")
    shutil.copyfile(img, R.IMG)
    syms = atosctl.load_symbols(os.path.join(ROOT, "build", "system", "kernel.elf"))
    out = []
    p, stop = R.start(R.aramis_args(os.path.join(ROOT, "build", "bios_mste.bin")))
    try:
        time.sleep(60)
        out.append(dbg("r"))
        out.append("stack:" + dbg("m a7 64"))
        out.append("caller:" + dbg("m $aa400 128"))
        out.append("callerd:" + dbg("d $aa430-$aa462"))
        for n in NAMES:
            if n in syms:
                out.append("%s @%x:%s" % (n, syms[n], dbg("m $%x 24" % syms[n])))
        t = "\n".join(out)
        m = re.search(r"kernel_fault_pc @\w+:.*?\n?\s*[0-9a-f]+:\s+((?:[0-9a-fA-F]{2} ){4})", t, re.S | re.I)
        if m:
            pc = int(m.group(1).replace(" ", ""), 16)
            out.append("disasm around pc %x:%s" % (pc, dbg("d $%x-$%x" % (max(pc - 24, 0), pc + 16))))
    finally:
        R.finish(p, stop)
    open(os.path.join(atosctl.WORK, "ARAMIS-FAULT.TXT"), "w").write("\n".join(out) + "\n")
