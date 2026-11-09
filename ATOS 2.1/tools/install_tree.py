#!/usr/bin/env python3
r"""Instalator DRZEW katalogow do obrazu AHDI FAT16 (8.3).

`install_file.py` podmienia tylko ISTNIEJACE pliki i nie tworzy katalogow,
`install_demos.py` umie tylko katalog w korzeniu.  Ten tool kopiuje całe
drzewo: tworzy brakujace katalogi (wielopoziomowe), zaklada wpisy "."/"..",
alokuje klastry i wpisuje pliki.

Uzycie:
    python3 install_tree.py <obraz.img> <katalog-w-obrazie> <katalog-host>

Nazwy sa obcinane do 8.3 i podnoszone do wielkich liter; pliki, ktorych
nazwy sie nie mieszcza (i nie da sie ich jednoznacznie skrocic), sa
pomijane z ostrzezeniem.  Zwraca liczbe skopiowanych plikow.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from install_demos import Volume, le16  # noqa: E402


def name11(name):
    """8.3 w wielkich literach; None gdy nazwa sie nie miesci."""
    up = name.upper()
    base, dot, ext = up.partition(".")
    if not base or len(base) > 8 or len(ext) > 3:
        return None
    return (base.ljust(8) + ext.ljust(3)).encode("latin1")


def dirents(v, chain):
    """Wpisy katalogu: root (chain None) albo lancuch klastrow."""
    if chain is None:
        return v.dirents_off(v.root_off, v.root_bytes)
    out = []
    for c in chain:
        out.extend(v.dirents_off(v.coff(c), v.cb))
    return out


def free_slot(v, chain):
    """Offset wolnego wpisu (0x00/0xE5) w katalogu; dorecza klaster gdy brak.

    Wpis 0x00 konczy katalog: wszystko za nim jest niewazne, choc moze tam
    zostac stary wpis (np. BPAGE.PRG w \\AUTO).  Zajmujac wpis 0x00 trzeba
    wiec postawic nowy znacznik konca w nastepnym wpisie, inaczej stary wpis
    "ozywa"."""
    def take(off, raw, i, limit):
        if raw[i] == 0x00 and i + 32 < limit:
            v.wr(off + i + 32, b"\x00")
        return off + i
    if chain is None:
        raw = v.rd(v.root_off, v.root_bytes)
        for i in range(0, len(raw), 32):
            if raw[i] in (0x00, 0xE5):
                return take(v.root_off, raw, i, len(raw))
        raise SystemExit("brak wolnego wpisu w katalogu glownym")
    for n, c in enumerate(chain):
        raw = v.rd(v.coff(c), v.cb)
        for i in range(0, len(raw), 32):
            if raw[i] in (0x00, 0xE5):
                if raw[i] == 0x00 and i + 32 >= len(raw) and n + 1 < len(chain):
                    v.wr(v.coff(chain[n + 1]), b"\x00")
                return take(v.coff(c), raw, i, len(raw))
    # katalog pelny: dolóz klaster (bez wpisow, same zera)
    last = chain[-1]
    new = v._alloc(1)[0]
    v._set_fat(new, 0xFFFF)
    v._set_fat(last, new)
    v.wr(v.coff(new), b"\x00" * v.cb)
    return v.coff(new)


def entry_bytes(name, attr, cluster, size):
    e = bytearray(32)
    e[0:11] = name
    e[11] = attr
    struct.pack_into("<H", e, 26, cluster)
    struct.pack_into("<I", e, 28, size)
    return bytes(e)


def find_in(v, chain, name):
    # exact name: a prefix match found the file AUTOEXEC.PRG for the folder
    # AUTO and a second AUTO folder was created next to the real one
    for e in dirents(v, chain):
        if e[1].upper() == name.upper():
            return e
    return None


def mkdir(v, chain, name):
    """Tworzy katalog `name` w katalogu `chain`; zwraca (chain, cluster)."""
    hit = find_in(v, chain, name)
    if hit and (hit[4] & 0x10):
        return v.chain(hit[2]), hit[2]
    c = v._alloc(1)[0]
    v._set_fat(c, 0xFFFF)
    parent = chain[0] if chain else 0
    dot = entry_bytes(b"." + b" " * 10, 0x10, c, 0)
    dotdot = entry_bytes(b".." + b" " * 9, 0x10, parent, 0)
    v.wr(v.coff(c), dot + dotdot + b"\x00" * (v.cb - 64))
    slot = free_slot(v, chain)
    v.wr(slot, entry_bytes(name11(name), 0x10, c, 0))
    return [c], c


def put_file(v, chain, name, data):
    existing = find_in(v, chain, name)
    old = v.chain(existing[2]) if existing else []
    for c in old:
        v._set_fat(c, 0)
    need = (len(data) + v.cb - 1) // v.cb
    pick = v._alloc(need) if need else []
    for i, c in enumerate(pick):
        v._set_fat(c, pick[i + 1] if i + 1 < len(pick) else 0xFFFF)
        chunk = data[i * v.cb:(i + 1) * v.cb]
        v.wr(v.coff(c), chunk + b"\x00" * (v.cb - len(chunk)))
    if existing:
        v.wr(existing[0], entry_bytes(name11(name), 0x20, pick[0] if pick else 0, len(data)))
    else:
        slot = free_slot(v, chain)
        v.wr(slot, entry_bytes(name11(name), 0x20, pick[0] if pick else 0, len(data)))
    return len(data)


def resolve_dir(v, parts, create):
    chain = None
    for p in parts:
        n11 = name11(p)
        if n11 is None:
            raise SystemExit("nazwa katalogu nie miesci sie w 8.3: " + p)
        hit = find_in(v, chain, p)
        if hit and (hit[4] & 0x10):
            chain = v.chain(hit[2])
        elif create:
            chain, _ = mkdir(v, chain, p)
        else:
            raise SystemExit("brak katalogu " + p)
    return chain


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    img, target, host = sys.argv[1], sys.argv[2], sys.argv[3]
    parts = [p for p in target.replace("/", "\\").split("\\") if p]
    v = Volume(img)
    chain = resolve_dir(v, parts, create=True)
    count = 0
    skipped = 0
    for root, dirs, files in os.walk(host):
        rel = os.path.relpath(root, host)
        sub = [] if rel == "." else [p for p in rel.split(os.sep) if p]
        cur = resolve_dir(v, parts + sub, create=True) if sub else chain
        for d in list(dirs):
            if name11(d) is None:
                print("  POMIJAM katalog (8.3):", d)
                dirs.remove(d)
                skipped += 1
        for f in files:
            if name11(f) is None:
                print("  POMIJAM plik (8.3):", f)
                skipped += 1
                continue
            src = os.path.join(root, f)
            data = open(src, "rb").read()
            put_file(v, cur, f, data)
            count += 1
    v.close()
    print("skopiowano %d plikow, pominieto %d" % (count, skipped))
    return 0


if __name__ == "__main__":
    sys.exit(main())
