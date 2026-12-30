#!/usr/bin/env python3
"""DISKS.APP (menedzer dyskow, ATOS_CALL_DISK 99), 30.12.2026.
Hatari Aramis, C: = obraz testowy (IDE master), IDE slave = pusty dysk 1 GB.
1. hak 20: DISKS.APP; w dol na IDE SLAVE; F1 NEW AHDI, rozmiar 300 MB + ADD,
   ADD (reszta, max 512 MB), F6 WRITE, YES - tabela AHDI + 2x FAT16.
2. Ponowne uruchomienie: ten sam dysk, F2 NEW MBR, ADD (calosc), WRITE, YES
   - MBR + FAT32.  Dysk rozruchowy (master) ma odmowic zapisu.
Po kazdym etapie obraz slave sprawdzany na hoscie: tabela, fsck.fat (gdy jest),
pyfatfs (gdy jest).  Wynik: work/DISKS-TEST.TXT, zrzuty release_disks_*.png"""
import os, shutil, struct, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)
def kd(sym, name, n=6):
    b = atosctl.read_mem(sym, name, n * 4)
    return [int.from_bytes(b[i:i + 4], "big") for i in range(0, n * 4, 4)]
def hook(sym, v):
    atosctl.send(["hatari-debug w $%x 0 0 0 %d" % (sym["kdbg_test_spawn"], v)])
def keys(*codes, pause=0.6):
    cmds = []
    for c in codes: cmds += ["hatari-event keypress %s" % c, "sleep %.1f" % pause]
    atosctl.send(cmds)
# hatari-event keypress: one character = that key, a number = a scancode
SC = {c: c for c in "0123456789"}
SC.update({"Y": 0x15, "E": 0x12, "S": 0x1f})
def typ(s): keys(*[SC[c] for c in s])
DOWN, ENTER, F1, F2, F3, F6 = 0x50, 0x1c, 0x3b, 0x3c, 0x3d, 0x40
SLAVE = os.path.join(atosctl.WORK, "disks-slave.img")
SECT = 1024 * 2048

def fsck(img, start, size, tag):
    part = img + ".part"
    with open(img, "rb") as f, open(part, "wb") as o:
        f.seek(start * 512); left = size * 512
        while left:
            b = f.read(min(left, 1 << 22)); o.write(b); left -= len(b)
    ok = True
    if shutil.which("fsck.fat"):
        r = subprocess.run(["fsck.fat", "-n", part], capture_output=True, text=True)
        log("    fsck.fat %s: rc %d %s" % (tag, r.returncode, r.stdout.strip().splitlines()[-1] if r.stdout.strip() else ""))
        ok = r.returncode == 0
    try:
        from pyfatfs.PyFatFS import PyFatFS
        fs = PyFatFS(part); fs.makedir("/Proba"); fs.writetext("/Proba/plik.txt", "x" * 5000); fs.close()
        fs = PyFatFS(part, read_only=True); ok = ok and len(fs.readtext("/Proba/plik.txt")) == 5000; fs.close()
        log("    pyfatfs %s: zapis/odczyt OK" % tag)
    except ImportError:
        pass
    except Exception as e:
        log("    pyfatfs %s: %s" % (tag, e)); ok = False
    os.unlink(part)
    return ok

def run(sym, stage):
    a = R.aramis_args(R.BIOS); i = a.index("--ide-master"); a[i + 2:i + 2] = ["--ide-slave", SLAVE]
    p, stop = R.start(a); res = {}
    try:
        if not atos_dev.wait_desktop(sym, timeout=240): log("  brak pulpitu"); return res
        time.sleep(3); hook(sym, 20); time.sleep(8); R.shot("disks_%d_start" % stage)
        k0 = kd(sym, "kdbg_disk")
        # a write to the boot disk (master, first in the list) must be refused
        keys(F1, F3, F6); typ("YES"); keys(ENTER); time.sleep(2)
        k1 = kd(sym, "kdbg_disk"); res["boot_safe"] = k1[2] == k0[2]
        log("  dysk rozruchowy: zapisy %d -> %d, odmowy %d" % (k0[2], k1[2], k1[3]))
        keys(0x41)                         # F7 undo
        keys(DOWN); time.sleep(2); R.shot("disks_%d_slave" % stage)
        if stage == 1:
            keys(F1); typ("300"); keys(ENTER); keys(F3)
        else:
            keys(F2); keys(F3)
        R.shot("disks_%d_plan" % stage)
        keys(F6); typ("YES"); keys(ENTER)
        for _ in range(90):
            time.sleep(2); k = kd(sym, "kdbg_disk")
            if k[5] > k1[5]: break
        time.sleep(3); R.shot("disks_%d_done" % stage)
        k = kd(sym, "kdbg_disk")
        log("  licznik: listy %d odczyty %d zapisy %d odmowy %d odlaczenia %d skany %d" % tuple(k))
        res["written"] = k[2] > 20 and k[4] >= 1 and k[5] >= 1
    finally:
        R.finish(p, stop)
    return res

def check(stage):
    with open(SLAVE, "rb") as f: s0 = f.read(512)
    ok = True
    if stage == 1:
        sm = sum(struct.unpack(">256H", s0)) & 0xffff
        parts = [(s0[0x1c6 + 12 * i], s0[0x1c7 + 12 * i:0x1ca + 12 * i], *struct.unpack(">II", s0[0x1ca + 12 * i:0x1d2 + 12 * i])) for i in range(4)]
        log("  AHDI: suma %04x, hd_siz %d, %s" % (sm, struct.unpack(">I", s0[0x1c2:0x1c6])[0],
            ", ".join("%s %d+%d" % (p[1].decode("latin1"), p[2], p[3]) for p in parts if p[0] & 1)))
        used = [p for p in parts if p[0] & 1]
        ok = sm == 0x1234 and len(used) == 2 and used[0][3] == 300 * 2048 and used[1][3] == 512 * 2048
        for n, p in enumerate(used): ok = fsck(SLAVE, p[2], p[3], "AHDI%d" % n) and ok
    else:
        e = s0[0x1be:0x1ce]; typ_, st, sz = e[4], *struct.unpack("<II", e[8:16])
        log("  MBR: 55AA %s, typ %02x, start %d, rozmiar %d" % (s0[510:512] == b"\x55\xaa", typ_, st, sz))
        ok = s0[510:512] == b"\x55\xaa" and typ_ == 0x0c and st == 2048 and sz == SECT - 2048
        ok = fsck(SLAVE, st, sz, "FAT32") and ok
    return ok

if __name__ == "__main__":
    sym = atosctl.load_symbols(); allres = {}
    shutil.copyfile(os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img"), R.IMG)
    with open(SLAVE, "wb") as f: f.truncate(SECT * 512)
    for stage in (1, 2):
        log("== etap %d: %s" % (stage, "AHDI 300 MB + 512 MB" if stage == 1 else "MBR FAT32 na calosc"))
        r = run(sym, stage)
        for k, v in r.items(): allres["%d_%s" % (stage, k)] = v
        allres["%d_image" % stage] = check(stage)
        if stage == 1: shutil.copyfile(SLAVE, SLAVE.replace(".img", "-ahdi.img"))
    for k in sorted(allres): log("  %-16s %s" % (k, "OK" if allres[k] else "BLAD"))
    ok = len(allres) == 6 and all(allres.values())
    log("WYNIK: " + ("PASS" if ok else "FAIL"))
    open(os.path.join(atosctl.WORK, "DISKS-TEST.TXT"), "w").write("\n".join(out) + "\n")
