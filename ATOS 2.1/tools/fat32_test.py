#!/usr/bin/env python3
"""MBR + FAT32 (29.12.2026).  Tworzy obraz 64 MB z tablica MBR i partycja FAT32
(pliki takze w klastrach powyzej 65535), podpina go w Hatari jako IDE slave,
uruchamia test jadra (kdbg_test_spawn 14: kernel_fat_selftest) i po wyjsciu
sprawdza obraz wlasnym czytnikiem FAT32.  030 + ET4000 i 060 + Radeon.
Wynik: work/FAT32-TEST.TXT"""
import os, shutil, struct, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
FIMG = "/tmp/atos-fat32.img"
out = []
def log(s):
    print(s, flush=True); out.append(s)
def fsum(b):
    s = 0
    for x in b: s = (((s << 5) | (s >> 27)) & 0xffffffff) ^ x
    return s

TOTAL = 131072; PSTART = 2048; PSIZE = TOTAL - PSTART; RES = 32
SPF = (PSIZE - RES + 2 + 129) // 130
CLUSTERS = PSIZE - RES - 2 * SPF
README = (b"ATOS FAT32 TEST\r\n" * 200)[:3000]
BIG = bytes(((i * 7) ^ (i >> 3)) & 0xff for i in range(120000))
DEL = b"x" * 1000

def name83(n):
    b, _, e = n.partition(".")
    return (b.ljust(8) + e.ljust(3)).encode()
def dirent(n, attr, cl, size):
    e = bytearray(32); e[0:11] = name83(n) if n not in (".", "..") else n.ljust(11).encode()
    e[11] = attr; struct.pack_into("<H", e, 20, cl >> 16); struct.pack_into("<H", e, 26, cl & 0xffff)
    struct.pack_into("<I", e, 28, size); struct.pack_into("<H", e, 24, 33); return bytes(e)

def make():
    img = bytearray(TOTAL * 512)
    mbr = bytearray(512); e = 446
    mbr[e] = 0; mbr[e + 4] = 0x0C; struct.pack_into("<II", mbr, e + 8, PSTART, PSIZE); mbr[510:512] = b"\x55\xaa"
    img[0:512] = mbr
    bs = bytearray(512); bs[0:3] = b"\xeb\x58\x90"; bs[3:11] = b"ATOSTEST"
    struct.pack_into("<HBHBHHBHHHII", bs, 11, 512, 1, RES, 2, 0, 0, 0xF8, 0, 32, 2, PSTART, PSIZE)
    struct.pack_into("<IHHIHH", bs, 36, SPF, 0, 0, 2, 1, 6)
    bs[64] = 0x80; bs[66] = 0x29; struct.pack_into("<I", bs, 67, 0x12345678); bs[71:82] = b"ATOS FAT32 "; bs[82:90] = b"FAT32   "
    bs[510:512] = b"\x55\xaa"
    fsi = bytearray(512); struct.pack_into("<I", fsi, 0, 0x41615252); struct.pack_into("<I", fsi, 484, 0x61417272)
    fsi[508:512] = b"\x00\x00\x55\xaa"
    fat = [0] * (CLUSTERS + 2); fat[0] = 0x0FFFFFF8; fat[1] = 0x0FFFFFFF
    data = {}
    def chain(cls, content):
        for i, c in enumerate(cls):
            fat[c] = cls[i + 1] if i + 1 < len(cls) else 0x0FFFFFFF
            data[c] = content[i * 512:(i + 1) * 512]
    chain([2], b"")
    rd = [3 + i for i in range(6)]; chain(rd, README)
    dl = [50, 51]; chain(dl, DEL)
    n = (len(BIG) + 511) // 512; h = n // 2
    big = list(range(70000, 70000 + h)) + list(range(90000, 90000 + n - h)); chain(big, BIG)
    sub = dirent(".", 0x10, 100, 0) + dirent("..", 0x10, 0, 0) + dirent("BIG.BIN", 0x20, big[0], len(BIG))
    chain([100], sub)
    root = dirent("README.TXT", 0x20, 3, len(README)) + dirent("DIR", 0x10, 100, 0) + dirent("DEL.TXT", 0x20, 50, len(DEL))
    data[2] = root
    free = sum(1 for c in range(2, CLUSTERS + 2) if fat[c] == 0)
    struct.pack_into("<II", fsi, 488, free, 200)
    base = PSTART * 512
    img[base:base + 512] = bs; img[base + 512:base + 1024] = fsi; img[base + 6 * 512:base + 7 * 512] = bs
    fb = b"".join(struct.pack("<I", v) for v in fat).ljust(SPF * 512, b"\0")
    for k in range(2): o = base + (RES + k * SPF) * 512; img[o:o + len(fb)] = fb
    dstart = base + (RES + 2 * SPF) * 512
    for c, b in data.items(): o = dstart + (c - 2) * 512; img[o:o + len(b)] = b
    open(FIMG, "wb").write(img)

class Fat32:
    def __init__(self, path):
        self.f = open(path, "rb").read(); b = PSTART * 512
        self.spf = struct.unpack_from("<I", self.f, b + 36)[0]
        self.fat0 = self.f[b + RES * 512:b + (RES + self.spf) * 512]
        self.fat1 = self.f[b + (RES + self.spf) * 512:b + (RES + 2 * self.spf) * 512]
        self.d = b + (RES + 2 * self.spf) * 512
        self.fsi = self.f[b + 512:b + 1024]
    def ent(self, c): return struct.unpack_from("<I", self.fat0, c * 4)[0] & 0x0FFFFFFF
    def chain(self, c):
        r = []
        while 2 <= c < CLUSTERS + 2 and len(r) <= CLUSTERS:
            r.append(c); c = self.ent(c)
        return r
    def read(self, c, size):
        b = b"".join(self.f[self.d + (x - 2) * 512:self.d + (x - 1) * 512] for x in self.chain(c)); return b[:size]
    def listdir(self, c):
        raw = self.read(c, 1 << 30); r = {}
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0: break
            if e[0] == 0xE5 or e[11] == 0x0F: continue
            n = e[0:8].decode().rstrip(); x = e[8:11].decode().rstrip()
            cl = struct.unpack_from("<H", e, 20)[0] << 16 | struct.unpack_from("<H", e, 26)[0]
            r[n + ("." + x if x else "")] = (e[11], cl, struct.unpack_from("<I", e, 28)[0])
        return r

def verify():
    v = Fat32(FIMG); ok = True
    def chk(c, msg):
        nonlocal ok
        log("    %-46s %s" % (msg, "OK" if c else "BLAD")); ok = ok and c
    chk(v.fat0 == v.fat1, "obie kopie FAT identyczne")
    f1 = struct.unpack_from("<I", v.fat0, 4)[0]
    chk(f1 & 0x08000000 and f1 & 0x04000000, "FAT[1]: wolumin czysty, bez bledow")
    root = v.listdir(2)
    chk("NEW.TXT" in root and root["NEW.TXT"][2] == 40000, "NEW.TXT ma 40000 bajtow")
    if "NEW.TXT" in root:
        exp = bytes((i ^ (i >> 8) ^ 0x5a) & 0xff for i in range(40000))
        chk(v.read(root["NEW.TXT"][1], 40000) == exp, "zawartosc NEW.TXT")
    chk("DEL.TXT" not in root and v.ent(50) == 0 and v.ent(51) == 0, "DEL.TXT skasowany, klastry wolne")
    chk("NEWDIR" in root and root["NEWDIR"][0] & 0x10, "katalog NEWDIR")
    if "NEWDIR" in root:
        sub = v.listdir(root["NEWDIR"][1])
        chk(sub.get("..", (0, 1, 0))[1] == 0, "'..' w NEWDIR wskazuje katalog glowny (0)")
        a = sub.get("A.TXT")
        chk(a and v.read(a[1], a[2]) == bytes(ord('A') + i % 26 for i in range(5000)), "NEWDIR\\A.TXT")
    chk(v.read(3, len(README)) == README, "README.TXT bez zmian")
    big = v.listdir(100).get("BIG.BIN")
    chk(big and v.read(big[1], big[2]) == BIG, "DIR\\BIG.BIN bez zmian (klastry > 65535)")
    seen = {}; cross = 0
    for name, (a, c, s) in list(root.items()) + [("BIG", (0, big[1] if big else 0, 0))]:
        if name in (".", ".."): continue
        for x in v.chain(c):
            if x in seen: cross += 1
            seen[x] = 1
    chk(cross == 0, "brak skrzyzowanych lancuchow")
    fr = struct.unpack_from("<I", v.fsi, 488)[0]
    real = sum(1 for c in range(2, CLUSTERS + 2) if v.ent(c) == 0)
    chk(fr == 0xFFFFFFFF or fr == real, "FSInfo: licznik wolnych nieznany albo zgodny")
    return ok

def run_machine(tag, start, kernel_fields):
    import atos_dev, atosctl, release_test as R
    sym = atosctl.load_symbols(); ok = False
    make()
    shutil.copyfile(os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img"), R.IMG)
    p, stop = start(R)
    try:
        if atos_dev.wait_desktop(sym, timeout=240):
            atosctl.send(["hatari-debug w $%x 0 0 0 14" % sym["kdbg_test_spawn"]]); time.sleep(25)
            b = atosctl.read_mem(sym, "kdbg_fat32", 64)
            k = [int.from_bytes(b[i:i + 4], "big") for i in range(0, 64, 4)]
            idv = k[1]; ids = bytes([(idv >> 16) & 255, (idv >> 8) & 255, idv & 255]).decode(errors="replace")
            log("  jadro: etap %d, woluminow %d, litera %s, id %s, wolne klastry %d, stan %x" % (
                k[0], k[13], chr(k[14]) if k[14] else "-", ids, k[2], k[12]))
            log("  odczyt: README suma %08x (oczek. %08x), BIG %d B suma %08x (oczek. %08x), wpisow w katalogu %d" % (
                k[3], fsum(README), k[4], k[5], fsum(BIG), k[6]))
            exp_new = fsum(bytes((i ^ (i >> 8) ^ 0x5a) & 0xff for i in range(40000)))
            log("  zapis: NEW.TXT %d, odczyt %08x (oczek. %08x), mkdir %d, NEWDIR\\A.TXT %d, delete %d" % (
                k[7] - (1 << 32) if k[7] >> 31 else k[7], k[8], exp_new, k[9], k[10], k[11]))
            ok = (k[0] == 7 and ids == "F32" and k[3] == fsum(README) and k[4] == len(BIG) and k[5] == fsum(BIG)
                  and k[7] == 0 and k[8] == exp_new and k[9] == 0 and k[10] == 0 and k[11] == 0)
    finally:
        R.finish(p, stop)
    log("  obraz po tescie:"); ok = verify() and ok
    try: shutil.copyfile(FIMG, os.path.join(atos_dev.ROOT, "work", "fat32-after-%s.img" % tag))
    except Exception: pass
    log("  -> " + ("PASS" if ok else "FAIL")); return ok

def start030(R):
    import atos_dev
    os.environ["HATARI_EXTRA"] = "--ide-slave " + FIMG
    atos_dev.IMG = R.IMG
    p = atos_dev.start_hatari(window=False, rom=R.BIOS, cpulevel=3)
    stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    os.environ.pop("HATARI_EXTRA", None)
    return p, stop
def start060(R):
    a = R.aramis_args(R.BIOS); i = a.index("--ide-master"); a[i + 2:i + 2] = ["--ide-slave", FIMG]
    return R.start(a)

if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "make":
        make(); print(FIMG, CLUSTERS, "klastrow"); sys.exit(0)
    import atosctl
    res = []
    log("== 030 + ET4000"); res.append(run_machine("030", start030, None))
    log("== 060 + Radeon 9000"); res.append(run_machine("060", start060, None))
    log("WYNIK: " + ("PASS" if all(res) else "FAIL"))
    open(os.path.join(atosctl.WORK, "FAT32-TEST.TXT"), "w").write("\n".join(out) + "\n")
