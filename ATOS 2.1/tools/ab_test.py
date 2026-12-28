#!/usr/bin/env python3
"""A/B kernel test in Hatari (TF536 + VOFA), with the freshly built BIOS ROM.

 1. fresh image, boot to the desktop, wait 35 s: the kernel must promote
    itself to \\SYSTEM\\KERNEL.BAK (kdbg_ab_state 3);
 2. KERNEL.SYS on that image is damaged (one byte inside the code, header and
    checksum field untouched): the BIOS must reject it, start KERNEL.BAK and
    reach the desktop; that kernel must report a backup boot (kdbg_ab_state 1).
Result: work/AB-TEST.TXT."""
import os, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl

ROM = os.path.join(atos_dev.ROOT, "build", "bios_mste.bin")

def boot_and_check(sym, label, want_state, wait_promote):
    p = atos_dev.start_hatari(window=False, rom=ROM)
    stop = threading.Event()
    th = threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True); th.start()
    try:
        up = atos_dev.wait_desktop(sym, timeout=200)
        state = None
        if up:
            time.sleep(wait_promote)
            state = int.from_bytes(atosctl.read_mem(sym, "kdbg_ab_state", 4), "big")
        atosctl.send(["hatari-shortcut quit"], timeout=20)
    finally:
        stop.set()
        time.sleep(2)
        if p.poll() is None:
            p.terminate()
        p.wait()
    ok = up and state == want_state
    line = "%-40s %s  desktop=%s kdbg_ab_state=%s (oczekiwano %d)" % (
        label, "PASS" if ok else "FAIL", "tak" if up else "NIE", "-" if state is None else hex(state), want_state)
    print(line, flush=True)
    return ok, line

def main():
    sym = atosctl.load_symbols()
    atos_dev.image(os.path.join(atos_dev.BASE, "ATOS.img"), with_bak=False)
    r1 = boot_and_check(sym, "1. rozruch + promocja do KERNEL.BAK", 3, 38)
    # damage KERNEL.SYS: flip one byte well inside the code
    k = open(os.path.join(atos_dev.ROOT, "build/system/KERNEL.SYS"), "rb").read()
    bad = bytearray(k); bad[0x2000] ^= 0xff
    tmp = "/tmp/ab-bad/KERNEL.SYS"; os.makedirs(os.path.dirname(tmp), exist_ok=True)
    open(tmp, "wb").write(bad)
    atos_dev.run([sys.executable, os.path.join(HERE, "install_boot_sys.py"), atos_dev.IMG, tmp],
                 check=True, stdout=atos_dev.subprocess.DEVNULL)
    r2 = boot_and_check(sym, "2. uszkodzony KERNEL.SYS -> KERNEL.BAK", 1, 38)
    # the kernel wrote KERNEL.NEW / deleted / renamed: the FAT must be clean
    fs = atos_dev.subprocess.run([sys.executable, os.path.join(HERE, "fat_fsck.py"), atos_dev.IMG, "--part", "1"],
                                 capture_output=True, text=True)
    last = (fs.stdout.strip().splitlines() or ["?"])[-1]
    r3 = (fs.returncode < 2, "%-40s %s  %s" % ("3. dysk po tescie (fsck)", "PASS" if fs.returncode < 2 else "FAIL", last))
    print(r3[1], flush=True)
    ok = r1[0] and r2[0] and r3[0]
    out = os.path.join(atosctl.WORK, "AB-TEST.TXT")
    open(out, "w").write("TEST JADRA A/B  (%s)\n%s\n%s\n%s\nWYNIK: %s\n" % (
        time.strftime("%Y-%m-%d %H:%M"), r1[1], r2[1], r3[1], "PASS" if ok else "FAIL"))
    print("WYNIK:", "PASS" if ok else "FAIL", "->", out)
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main())
