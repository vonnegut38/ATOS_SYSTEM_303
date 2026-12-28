#!/usr/bin/env python3
"""Boot check on a 68040 in Hatari (Mega ST + TF536 ALT-RAM/IDE + VOFA ET4000,
--cpulevel 4), freshly built BIOS ROM and kernel.  Reports how far the boot
got: desktop pid, where the kernel code runs (kernel_text_delta: 0 = ST-RAM),
the CPU type the kernel saw, the PC/SR at the end and the last console lines.
Result: work/CPU040.TXT, screenshot ../work/atos-shots/cpu040.png."""
import os, re, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl

def main():
    sym = atosctl.load_symbols()
    atos_dev.image(os.path.join(atos_dev.BASE, "ATOS.img"))
    rom = os.path.join(atos_dev.ROOT, "build", "bios_mste.bin")
    p = atos_dev.start_hatari(window=False, rom=rom, cpulevel=4)
    stop = threading.Event()
    threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    lines = ["TEST 68040 (%s)" % time.strftime("%Y-%m-%d %H:%M")]
    try:
        # What the BIOS detected, read early (its RAM is reused later).
        bsym = atosctl.load_symbols(os.path.join(atos_dev.ROOT, "build", "bios_mste.elf"))
        time.sleep(8)
        try:
            g = atosctl.read_mem(bsym, "g_system", 4)
            lines.append("BIOS g_system: machine=%d cpu_type=%d fpu=%d" % (g[0], g[1], g[2]))
        except SystemExit as e:
            lines.append("BIOS g_system: brak odczytu (%s)" % e)
        up = atos_dev.wait_desktop(sym, timeout=150)
        def rd(name, n=4):
            try:
                return int.from_bytes(atosctl.read_mem(sym, name, n), "big")
            except (SystemExit, KeyError):
                return None
        lines.append("pulpit:            %s" % ("TAK, pid %d" % rd("kernel_desktop_pid") if up else "NIE"))
        lines.append("kernel_cpu_type:   %s" % rd("kernel_cpu_type", 1))
        d = rd("kernel_text_delta")
        lines.append("kernel_text_delta: %s (%s)" % (hex(d) if d is not None else "?",
                     "kod jadra w ST-RAM" if d == 0 else "kod jadra w ALT/TT-RAM"))
        atosctl.send(["hatari-debug r", "sleep 0.5"])
        t = open(atosctl.LOG, errors="replace").read()
        i = t.rfind("> r")
        m = re.search(r"SR=(\w+).*?Next PC: ([0-9a-f]+)", t[i:], re.S)
        if m:
            lines.append("SR=%s PC=%s" % (m.group(1), m.group(2)))
        shot, path = atosctl.shot("cpu040")
        atosctl.send(shot)
        con = [l for l in t.splitlines() if l and not l.startswith(("VOFA", ">", "0"))]
        lines.append("ostatnie linie konsoli:")
        lines += ["  " + l[:120] for l in con[-15:]]
        atosctl.send(["hatari-shortcut quit"], timeout=20)
    finally:
        stop.set(); time.sleep(2)
        if p.poll() is None:
            p.terminate()
        p.wait()
    out = os.path.join(atosctl.WORK, "CPU040.TXT")
    open(out, "w").write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0

if __name__ == "__main__":
    sys.exit(main())
