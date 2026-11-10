#!/usr/bin/env python3
r"""Sprawdzanie (i ostrozna naprawa) obrazu dysku AHDI z partycjami FAT16.

Uzycie:
    python3 fat_fsck.py <obraz.img> [--part N] [--fix] [-v]

Bez --fix narzedzie TYLKO CZYTA (obraz otwierany w trybie "rb").
Sprawdza kazda partycje GEM/BGM z tablicy w sektorze glownym:

  * BPB: rozmiar sektora, klastra, liczba FAT, zakresy,
  * FAT1 == FAT2 (liczba roznych wpisow),
  * drzewo katalogow od korzenia:
      - numer klastra w zakresie, lancuch bez petli, bez wolnych/zlych klastrow,
      - dlugosc lancucha pliku zgodna z rozmiarem,
      - klastry wspoldzielone przez dwa wpisy (cross-link),
      - "." i ".." w podkatalogach,
      - wpisy ZA znacznikiem konca katalogu (0x00), ktore wygladaja na wazne
        (system ich nie widzi, ale zle narzedzie moze je "wskrzesic"),
      - niedozwolone znaki w nazwach 8.3,
  * klastry zgubione (zajete w FAT, nieuzywane przez zaden wpis).

--fix naprawia TYLKO rzeczy bezpieczne i jednoznaczne:
  * zwalnia klastry zgubione,
  * kopiuje FAT1 do FAT2, gdy sie roznia (FAT1 jest tym, ktory czyta ATOS),
  * zeruje wpisy za znacznikiem konca katalogu.
Wszystko inne jest tylko raportowane.  Przed --fix zrob kopie obrazu.

Kod wyjscia: 0 = czysto, 1 = ostrzezenia, 2 = bledy, 3 = nie da sie czytac.
"""
import argparse
import struct
import sys

BAD_NAME_CHARS = set(b'"*+,/:;<=>?[\\]|')


def le16(b, o):
    return b[o] | (b[o + 1] << 8)


def le32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


class Report:
    def __init__(self, verbose):
        self.errors = 0
        self.warnings = 0
        self.verbose = verbose
        self.fixes = 0

    def err(self, msg):
        self.errors += 1
        print("  BLAD:  " + msg)

    def warn(self, msg):
        self.warnings += 1
        print("  UWAGA: " + msg)

    def info(self, msg):
        if self.verbose:
            print("  " + msg)


def partitions(f):
    f.seek(0)
    root = f.read(512)
    out = []
    for i in range(4):
        e = 0x1C6 + i * 12
        flag = root[e]
        pid = root[e + 1:e + 4]
        start = be32(root, e + 4)
        size = be32(root, e + 8)
        if flag & 1 and pid in (b"GEM", b"BGM") and start and size:
            out.append((i + 1, pid.decode(), start, size))
    return out


class Fat16:
    def __init__(self, f, start, size, rep, writable):
        self.f = f
        self.rep = rep
        self.writable = writable
        self.base = start * 512
        bpb = self.rd(self.base, 512)
        self.bps = le16(bpb, 11)
        self.spc = bpb[13]
        self.reserved = le16(bpb, 14)
        self.fats = bpb[16]
        self.roots = le16(bpb, 17)
        total = le16(bpb, 19) or le32(bpb, 32)
        self.spf = le16(bpb, 22)
        ok = (self.bps in (512, 1024, 2048, 4096, 8192, 16384) and self.spc in (1, 2, 4, 8, 16, 32, 64)
              and self.fats in (1, 2) and self.spf and self.roots and self.reserved)
        if not ok:
            raise ValueError("niepoprawny BPB (bps=%d spc=%d fats=%d spf=%d roots=%d)"
                             % (self.bps, self.spc, self.fats, self.spf, self.roots))
        self.fat_off = self.base + self.reserved * self.bps
        self.root_off = self.fat_off + self.fats * self.spf * self.bps
        self.root_bytes = ((self.roots * 32 + self.bps - 1) // self.bps) * self.bps
        self.data_off = self.root_off + self.root_bytes
        self.cb = self.spc * self.bps
        data_sectors = total - (self.data_off - self.base) // self.bps
        self.nclusters = min(data_sectors // self.spc + 2, self.spf * self.bps // 2)
        if total * self.bps > size * 512 + self.bps:
            rep.warn("BPB opisuje %d B, partycja ma %d B" % (total * self.bps, size * 512))
        self.fat = [bytearray(self.rd(self.fat_off + k * self.spf * self.bps, self.spf * self.bps))
                    for k in range(self.fats)]
        rep.info("bps=%d spc=%d klaster=%d B, FAT x%d po %d sekt., wpisow root=%d, klastrow=%d"
                 % (self.bps, self.spc, self.cb, self.fats, self.spf, self.roots, self.nclusters - 2))

    def rd(self, off, n):
        self.f.seek(off)
        return self.f.read(n)

    def wr(self, off, data):
        assert self.writable
        self.f.seek(off)
        self.f.write(data)

    def nxt(self, c):
        return le16(self.fat[0], c * 2)

    def coff(self, c):
        return self.data_off + (c - 2) * self.cb


def check_partition(img, f, num, kind, start, size, rep, fix):
    print("Partycja %d (%s), start %d, %d MB" % (num, kind, start, size * 512 // 1048576))
    try:
        v = Fat16(f, start, size, rep, fix)
    except ValueError as e:
        rep.err(str(e))
        return

    # FAT1 vs FAT2
    if v.fats == 2 and v.fat[0] != v.fat[1]:
        diff = sum(1 for c in range(v.nclusters) if v.fat[0][c * 2:c * 2 + 2] != v.fat[1][c * 2:c * 2 + 2])
        rep.warn("FAT1 i FAT2 roznia sie w %d wpisach" % diff)
        if fix:
            v.wr(v.fat_off + v.spf * v.bps, bytes(v.fat[0]))
            v.fat[1] = bytearray(v.fat[0])
            rep.fixes += 1
            print("  NAPRAWA: FAT1 skopiowany do FAT2")

    owner = {}          # cluster -> path
    stats = {"files": 0, "dirs": 0, "bytes": 0}

    def walk_chain(c, path):
        chain = []
        seen = set()
        while True:
            if c < 2 or c >= v.nclusters:
                rep.err("%s: klaster %d poza zakresem" % (path, c))
                break
            if c in seen:
                rep.err("%s: petla w lancuchu FAT (klaster %d)" % (path, c))
                break
            seen.add(c)
            chain.append(c)
            n = v.nxt(c)
            if n == 0:
                rep.err("%s: lancuch prowadzi do WOLNEGO klastra (po %d)" % (path, c))
                break
            if n == 0xFFF7:
                rep.err("%s: lancuch prowadzi do ZLEGO klastra (po %d)" % (path, c))
                break
            if n >= 0xFFF8:
                break
            c = n
        for k in chain:
            if k in owner:
                rep.err("%s: klaster %d jest tez w %s (cross-link)" % (path, k, owner[k]))
            else:
                owner[k] = path
        return chain

    def parse_dir(raw, path, is_root):
        entries = []
        ended = False
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if len(e) < 32:
                break
            if e[0] == 0:
                ended = True
                # anything after the terminator that looks live?
                stale = []
                for j in range(i + 32, len(raw), 32):
                    s = raw[j:j + 32]
                    if len(s) == 32 and s[0] not in (0, 0xE5) and (s[11] & 0x0F) != 0x0F \
                            and all(32 <= ch < 127 for ch in s[:11]):
                        stale.append((j, s[:11].decode("latin1")))
                if stale:
                    rep.warn("%s: %d wpis(ow) za znacznikiem konca katalogu, np. '%s'"
                             % (path or "\\", len(stale), stale[0][1].strip()))
                return entries, i, stale
            if e[0] == 0xE5 or (e[11] & 0x0F) == 0x0F:
                continue
            entries.append(e)
        return entries, None if not ended else len(raw), []

    def check_dir(raw_offsets, raw, path, is_root, self_cluster, parent_cluster):
        entries, end_at, stale = parse_dir(raw, path, is_root)
        if stale and fix:
            # zero every slot after the terminator; map back to disk offsets
            for j, _ in stale:
                off = raw_offsets(j)
                v.wr(off, b"\x00" * 32)
            rep.fixes += 1
            print("  NAPRAWA: %s: wyzerowano wpisy za znacznikiem konca" % (path or "\\"))
        dots = {}
        for e in entries:
            name = e[:8].decode("latin1").rstrip()
            ext = e[8:11].decode("latin1").rstrip()
            attr = e[11]
            cl = le16(e, 26)
            sz = le32(e, 28)
            if attr & 0x08:            # volume label
                continue
            if name in (".", ".."):
                dots[name] = cl
                continue
            full = (path + "\\" + name + ("." + ext if ext else ""))
            raw_name = e[:11]
            if raw_name[0] == 0x20 or any(ch < 0x20 or ch in BAD_NAME_CHARS for ch in raw_name if ch != 0x05):
                rep.warn("%s: niedozwolone znaki w nazwie" % full)
            if attr & 0x10:
                stats["dirs"] += 1
                if cl == 0:
                    rep.err("%s: katalog bez klastra" % full)
                    continue
                if cl < 2 or cl >= v.nclusters:
                    rep.err("%s: katalog wskazuje klaster %d poza zakresem" % (full, cl))
                    continue
                if cl in owner:
                    rep.err("%s: klaster %d jest tez w %s (cross-link)" % (full, cl, owner[cl]))
                    continue
                chain = walk_chain(cl, full)
                data = b"".join(v.rd(v.coff(c), v.cb) for c in chain)

                def mk(chain_):
                    return lambda j: v.coff(chain_[j // v.cb]) + j % v.cb
                check_dir(mk(chain), data, full, False, cl, self_cluster)
            else:
                stats["files"] += 1
                stats["bytes"] += sz
                if sz == 0:
                    if cl != 0:
                        rep.warn("%s: pusty plik ma klaster %d" % (full, cl))
                        walk_chain(cl, full)
                    continue
                if cl == 0:
                    rep.err("%s: %d B, ale brak klastra" % (full, sz))
                    continue
                chain = walk_chain(cl, full)
                need = (sz + v.cb - 1) // v.cb
                if len(chain) < need:
                    rep.err("%s: %d B potrzebuje %d klastrow, lancuch ma %d" % (full, sz, need, len(chain)))
                elif len(chain) > need:
                    rep.warn("%s: lancuch dluzszy niz rozmiar (%d > %d klastrow)" % (full, len(chain), need))
        if not is_root:
            if dots.get(".") != self_cluster:
                rep.warn("%s: wpis '.' = %s, oczekiwano %d" % (path, dots.get("."), self_cluster))
            if dots.get("..") != parent_cluster:
                rep.warn("%s: wpis '..' = %s, oczekiwano %d" % (path, dots.get(".."), parent_cluster))

    root_raw = v.rd(v.root_off, v.root_bytes)
    check_dir(lambda j: v.root_off + j, root_raw, "", True, 0, 0)

    # lost clusters
    lost = [c for c in range(2, v.nclusters) if v.nxt(c) not in (0, 0xFFF7) and c not in owner]
    used = sum(1 for c in range(2, v.nclusters) if v.nxt(c) != 0)
    if lost:
        rep.warn("%d klastrow zgubionych (%d KB) - zajete w FAT, nikt ich nie uzywa"
                 % (len(lost), len(lost) * v.cb // 1024))
        if fix:
            for c in lost:
                for k in range(v.fats):
                    v.wr(v.fat_off + k * v.spf * v.bps + c * 2, b"\x00\x00")
                    v.fat[k][c * 2:c * 2 + 2] = b"\x00\x00"
            rep.fixes += 1
            print("  NAPRAWA: zwolniono %d klastrow" % len(lost))
    free = v.nclusters - 2 - used
    print("  %d plikow, %d katalogow, %d MB danych; wolne %d MB z %d MB"
          % (stats["files"], stats["dirs"], stats["bytes"] // 1048576,
             free * v.cb // 1048576, (v.nclusters - 2) * v.cb // 1048576))


def main():
    ap = argparse.ArgumentParser(description="fsck dla obrazow AHDI FAT16 (ATOS)")
    ap.add_argument("image")
    ap.add_argument("--part", type=int, help="tylko partycja N (1-4)")
    ap.add_argument("--fix", action="store_true", help="bezpieczne naprawy (zrob kopie!)")
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    rep = Report(a.v)
    try:
        f = open(a.image, "r+b" if a.fix else "rb")
    except OSError as e:
        print("nie moge otworzyc %s: %s" % (a.image, e))
        return 3
    with f:
        parts = partitions(f)
        if not parts:
            print("brak partycji GEM/BGM w sektorze glownym")
            return 3
        for num, kind, start, size in parts:
            if a.part and num != a.part:
                continue
            check_partition(a.image, f, num, kind, start, size, rep, a.fix)
    print("WYNIK: %d bledow, %d ostrzezen%s" % (rep.errors, rep.warnings,
          (", %d napraw" % rep.fixes) if a.fix else ""))
    return 2 if rep.errors else (1 if rep.warnings else 0)


if __name__ == "__main__":
    sys.exit(main())
