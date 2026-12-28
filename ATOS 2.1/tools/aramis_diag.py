#!/usr/bin/env python3
"""Aramis 060 + PCI Radeon boot diagnosis (macOS host): which part stops the boot.
  1. our BIOS      + release image       2. DeepSeek BIOS-ARAMIS + release image
  3. our BIOS      + DeepSeek ATOS-ARAMIS.img
Each run: 75 s, then PC (mapped to a BIOS / kernel symbol), screenshot.
Report: work/ARAMIS-DIAG.TXT."""
import bisect, gzip, os, re, shutil, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R

ROOT = atos_dev.ROOT
out = []
def log(s):
    print(s, flush=True); out.append(s)

def symmap(elf):
    s = atosctl.load_symbols(elf)
    return sorted((v, k) for k, v in s.items() if v and not k.startswith("."))

def name(table, pc):
    i = bisect.bisect_right([v for v, _ in table], pc) - 1
    return "%s+%x" % (table[i][1], pc - table[i][0]) if i >= 0 else "?"

def run(tag, bios, image):
    log("== %s: BIOS %s, obraz %s" % (tag, os.path.basename(bios), os.path.basename(image)))
    shutil.copyfile(image, R.IMG)
    p, stop = R.start(R.aramis_args(bios))
    try:
        time.sleep(75)
        pcs = []
        for _ in range(5):
            atosctl.send(["hatari-debug r", "sleep 0.3"])
            t = open(atosctl.LOG, errors="replace").read(); i = t.rfind("> r")
            m = re.search(r"SR=(\w+).*?Next PC: ([0-9a-f]+)", t[i:], re.S)
            if m:
                pcs.append(int(m.group(2), 16))
            time.sleep(0.5)
        bt = symmap(os.path.join(ROOT, "build", "bios_mste.elf"))
        kt = symmap(os.path.join(ROOT, "build", "system", "kernel.elf"))
        for pc in pcs:
            where = name(bt, pc) if 0xE00000 <= pc < 0xE40000 else name(kt, pc) if pc < 0x100000 else "ALT-RAM"
            log("  PC %08x  %s" % (pc, where))
        atosctl.send(atosctl.shot("diag_" + tag)[0] + ["sleep 0.5"])
        con = [l for l in open(atosctl.LOG, errors="replace").read().splitlines()
               if l.startswith(("RADEON", "INFO", "WARN", "ERROR", "PCI"))]
        log("  konsola: " + " | ".join(c[:90] for c in con[-4:]))
    finally:
        R.finish(p, stop)

if __name__ == "__main__":
    rel = os.path.join(ROOT, "work", "ATOS21_beta3_IDE_ACSI.img")
    ds_img = "/tmp/ATOS-ARAMIS-ds.img"
    with gzip.open(os.path.join(R.ARAMIS, "ATOS-ARAMIS.img.gz")) as g, open(ds_img, "wb") as f:
        shutil.copyfileobj(g, f)
    ours = os.path.join(ROOT, "build", "bios_mste.bin")
    theirs = os.path.join(R.ARAMIS, "BIOS-ARAMIS.bin")
    run("1", ours, rel)
    run("2", theirs, rel)
    run("3", ours, ds_img)
    open(os.path.join(atosctl.WORK, "ARAMIS-DIAG.TXT"), "w").write("\n".join(out) + "\n")
