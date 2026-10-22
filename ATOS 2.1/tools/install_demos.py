#!/usr/bin/env python3
"""Install the ATOS DEMOS pack (\\DEMOS + six .APP + desktop/launcher entries)
into an AHDI FAT16 image.

Usage:
    python3 tools/install_demos.py <image.img> [--build build/system]
                                   [--no-launch] [--no-desktop] [--verify]

What it does (idempotent):
  1. creates \\DEMOS when missing (FAT16 root directory entry + "."/".."),
  2. installs PLASMA/TUNNEL/FLAMES/ROTOZOOM/SCALER/WOBBLE from
     build/system/DEMO_<NAME>.APP to \\DEMOS\\<NAME>.APP (overwrites,
     allocates only the clusters the new file needs, updates both FATs),
  3. appends "DEMOS=*D\\DEMOS" to \\SYSTEM\\LAUNCH.CFG when missing,
  4. appends "DEMOS=<free cell>" to \\SYSTEM\\DESKTOP.CFG when missing,
  5. --verify re-reads every installed file and compares its size.

The image must be built from the current tree: the effects need the kernel
syscalls ATOS_CALL_BLIT8 (89) and ATOS_CALL_PALETTE (90).  Stop Hatari before
writing (it caches FAT writes and would overwrite this from its own copy).

The on-disk format code is deliberately self-contained (the same layout as
display-demo/install_file.py and tools/img_mkdir.py) so the production tool
does not depend on the test directory.
"""
import argparse
import os
import struct
import sys

FX = ["PLASMA", "TUNNEL", "FLAMES", "ROTOZOOM", "SCALER", "WOBBLE"]
LAUNCH_LINE = "DEMOS=*D\\DEMOS"


def le16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def le32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


class Volume:
    """Minimal AHDI FAT16 reader/writer (MBR partition 1)."""

    def __init__(self, path):
        self.f = open(path, "r+b")
        root = self.rd(0, 512)
        base = be32(root, 0x1C6 + 4) * 512          # first partition start
        bpb = self.rd(base, 512)
        self.bps = le16(bpb, 11)
        self.spc = bpb[13]
        self.reserved = le16(bpb, 14)
        self.fats = bpb[16]
        self.roots = le16(bpb, 17)
        self.spf = le16(bpb, 22) or le32(bpb, 36)
        self.fat_off = base + self.reserved * self.bps
        self.root_off = self.fat_off + self.fats * self.spf * self.bps
        self.root_bytes = ((self.roots * 32 + self.bps - 1) // self.bps) * self.bps
        self.data_off = self.root_off + self.root_bytes
        self.cb = self.spc * self.bps
        self.fat = self.rd(self.fat_off, self.spf * self.bps)
        self.nclusters = len(self.fat) // 2

    # -- low level ---------------------------------------------------------
    def rd(self, off, n):
        self.f.seek(off)
        return self.f.read(n)

    def wr(self, off, data):
        self.f.seek(off)
        self.f.write(data)

    def fat_next(self, c):
        return le16(self.fat, c * 2)

    def chain(self, c):
        out = []
        seen = set()
        while 2 <= c < 0xFFF8 and c not in seen and len(out) < self.nclusters:
            out.append(c)
            seen.add(c)
            c = self.fat_next(c)
        return out

    def _set_fat(self, c, value):
        for k in range(self.fats):
            off = self.fat_off + k * self.spf * self.bps + c * 2
            self.wr(off, struct.pack("<H", value))
        self.fat = self.rd(self.fat_off, self.spf * self.bps)

    def _alloc(self, count):
        free = []
        for c in range(2, self.nclusters):
            if le16(self.fat, c * 2) == 0:
                free.append(c)
                if len(free) == count:
                    return free
        raise SystemExit("brak miejsca: potrzeba %d klastrow, wolnych %d"
                         % (count, len(free)))

    def _free(self, chain):
        for c in chain:
            self._set_fat(c, 0)

    def coff(self, c):
        return self.data_off + (c - 2) * self.cb

    # -- directories -------------------------------------------------------
    def dirents_off(self, off, size, folder_chain=None):
        """[(entry_offset, name, cluster, size, attr)] for a directory."""
        if folder_chain is None:
            raw = self.rd(off, size)
            out = []
            for i in range(0, len(raw), 32):
                e = raw[i:i + 32]
                if not e or e[0] == 0:
                    break
                if e[0] == 0xE5 or (e[11] & 0x0F) == 0x0F:
                    continue
                nm = (e[:8].decode("latin1").rstrip(" ") + "." +
                      e[8:11].decode("latin1").rstrip(" ")).strip(".")
                out.append((off + i, nm, le16(e, 26), le32(e, 28), e[11]))
            return out
        out = []
        for c in folder_chain:
            out.extend(self.dirents_off(self.coff(c), self.cb))
        return out

    def root_entries(self):
        return self.dirents_off(self.root_off, self.root_bytes)

    def find(self, path):
        """(entry_offset, cluster, size, attr, folder_chain|None) or None."""
        parts = [p for p in path.replace("/", "\\").split("\\") if p]
        folder = None
        for i, part in enumerate(parts):
            entries = (self.root_entries() if folder is None
                       else self.dirents_off(0, 0, folder))
            hit = next((e for e in entries if e[1].upper() == part.upper()), None)
            if not hit:
                return None
            if i == len(parts) - 1:
                return (hit[0], hit[2], hit[3], hit[4], folder)
            if not (hit[4] & 0x10):
                return None
            folder = self.chain(hit[2])
        return None

    def _entry_bytes(self, name11, attr, cluster, size):
        e = bytearray(32)
        e[0:11] = name11
        e[11] = attr
        struct.pack_into("<H", e, 26, cluster)
        struct.pack_into("<I", e, 28, size)
        return bytes(e)

    @staticmethod
    def _name11(name):
        base, _, ext = name.upper().partition(".")
        return base[:8].ljust(8).encode("latin1") + ext[:3].ljust(3).encode("latin1")

    def mkdir(self, name):
        """Create a root-level 8.3 directory; returns False if it exists."""
        if self.find("\\" + name):
            return False
        c = self._alloc(1)[0]
        self._set_fat(c, 0xFFFF)
        self.wr(self.coff(c), b"")
        dot = self._entry_bytes(b"." + b" " * 10, 0x10, c, 0)
        dotdot = self._entry_bytes(b".." + b" " * 9, 0x10, 0, 0)
        self.wr(self.coff(c), dot + dotdot + b"\x00" * (self.cb - 64))
        slot = None
        raw = self.rd(self.root_off, self.root_bytes)
        for i in range(0, len(raw), 32):
            if raw[i] in (0x00, 0xE5):
                slot = self.root_off + i
                break
        if slot is None:
            raise SystemExit("brak wolnego wpisu w katalogu glownym")
        self.wr(slot, self._entry_bytes(self._name11(name), 0x10, c, 0))
        return True

    # -- files -------------------------------------------------------------
    def read_file(self, path):
        hit = self.find(path)
        if not hit:
            raise SystemExit("brak pliku " + path)
        off, cl, size, attr, folder = hit
        out = bytearray()
        for c in self.chain(cl):
            out += self.rd(self.coff(c), self.cb)
            if len(out) >= size:
                break
        return bytes(out[:size])

    def put_file(self, path, data):
        """Create or overwrite a file; allocates only what the new size needs."""
        parts = [p for p in path.replace("/", "\\").split("\\") if p]
        if len(parts) < 2:
            folder_chain = None
        else:
            d = self.find("\\" + parts[0])
            if not d:
                raise SystemExit("brak katalogu " + parts[0])
            folder_chain = self.chain(d[1])
        name = parts[-1]
        existing = self.find(path)
        old_chain = self.chain(existing[1]) if existing else []
        # free clusters of the old chain first: they count as available
        for c in old_chain:
            self._set_fat(c, 0)
        need = (len(data) + self.cb - 1) // self.cb
        pick = self._alloc(need) if need else []
        for i, c in enumerate(pick):
            self._set_fat(c, pick[i + 1] if i + 1 < len(pick) else 0xFFFF)
            chunk = data[i * self.cb:(i + 1) * self.cb]
            self.wr(self.coff(c), chunk + b"\x00" * (self.cb - len(chunk)))
        entry = self._entry_bytes(self._name11(name), 0x20,
                                  pick[0] if pick else 0, len(data))
        if existing:
            self.wr(existing[0], entry)
        else:
            slot = None
            if folder_chain is None:
                raw = self.rd(self.root_off, self.root_bytes)
                for i in range(0, len(raw), 32):
                    if raw[i] in (0x00, 0xE5):
                        slot = self.root_off + i
                        break
            else:
                for c in folder_chain:
                    raw = self.rd(self.coff(c), self.cb)
                    for i in range(0, len(raw), 32):
                        if raw[i] in (0x00, 0xE5):
                            slot = self.coff(c) + i
                            break
                    if slot:
                        break
            if slot is None:
                raise SystemExit("brak wolnego wpisu dla " + path)
            self.wr(slot, entry)
        self.f.flush()
        return len(data)

    def close(self):
        self.f.flush()
        self.f.close()


def free_cell(cfg):
    """First free desktop cell (column,row) from DESKTOP.CFG's LABEL=gx,gy."""
    used = set()
    for line in cfg.splitlines():
        if "=" not in line or line.lstrip().startswith((";", "#")):
            continue
        val = line.split("=", 1)[1].strip()
        if "," in val and val.split(",")[0].isdigit() and val.split(",")[1].isdigit():
            used.add((int(val.split(",")[0]), int(val.split(",")[1])))
    for gy in range(0, 8):
        for gx in range(1, 6):
            if (gx, gy) not in used:
                return gx, gy
    return 1, 0


def main():
    ap = argparse.ArgumentParser(description="Install ATOS DEMOS into an image")
    ap.add_argument("image")
    ap.add_argument("--build", default="build/system")
    ap.add_argument("--no-launch", action="store_true")
    ap.add_argument("--no-desktop", action="store_true")
    ap.add_argument("--verify", action="store_true")
    a = ap.parse_args()

    if not os.path.exists(a.image):
        raise SystemExit("brak obrazu " + a.image)
    v = Volume(a.image)
    created = v.mkdir("DEMOS")
    print("\\DEMOS: %s" % ("utworzony" if created else "juz jest"))

    for fx in FX:
        src = os.path.join(a.build, "DEMO_%s.APP" % fx)
        if not os.path.exists(src):
            raise SystemExit("brak %s - zrob `make TOS=1 demos`" % src)
        data = open(src, "rb").read()
        n = v.put_file("\\DEMOS\\%s.APP" % fx, data)
        print("  \\DEMOS\\%s.APP <- %s (%d B)" % (fx, os.path.basename(src), n))

    if not a.no_launch:
        cfg = v.read_file("\\SYSTEM\\LAUNCH.CFG").decode("latin1")
        if any(l.split("=", 1)[0].strip().upper() == "DEMOS"
               for l in cfg.splitlines() if "=" in l and not l.lstrip().startswith((";", "#"))):
            print("LAUNCH.CFG: wpis DEMOS juz jest")
        else:
            if cfg and not cfg.endswith("\n"):
                cfg += "\n"
            cfg += LAUNCH_LINE + "\n"
            v.put_file("\\SYSTEM\\LAUNCH.CFG", cfg.encode("latin1"))
            print("LAUNCH.CFG: dodano %s" % LAUNCH_LINE)

    if not a.no_desktop:
        cfg = v.read_file("\\SYSTEM\\DESKTOP.CFG").decode("latin1")
        labels = [l.split("=", 1)[0].strip().upper()
                  for l in cfg.splitlines() if "=" in l]
        if "DEMOS" in labels:
            print("DESKTOP.CFG: pozycja DEMOS juz jest")
        else:
            gx, gy = free_cell(cfg)
            if cfg and not cfg.endswith("\n"):
                cfg += "\n"
            cfg += "DEMOS=%d,%d\n" % (gx, gy)
            v.put_file("\\SYSTEM\\DESKTOP.CFG", cfg.encode("latin1"))
            print("DESKTOP.CFG: dodano DEMOS=%d,%d" % (gx, gy))

    if a.verify:
        ok = True
        for fx in FX:
            src = open(os.path.join(a.build, "DEMO_%s.APP" % fx), "rb").read()
            got = v.read_file("\\DEMOS\\%s.APP" % fx)
            same = got == src
            ok &= same
            print("  verify %-8s %d B %s" % (fx, len(got), "OK" if same else "ROZNICA"))
        if not ok:
            raise SystemExit("weryfikacja nieudana")

    v.close()
    print("gotowe: %s" % a.image)
    return 0


if __name__ == "__main__":
    sys.exit(main())
