#!/usr/bin/env python3
"""720 KB Atari floppy (.ST) with \\AUTO\\ATOSBOOT.PRG + \\AUTO\\ATOSBIOS.IMG.

For a Mega ST whose ROM holds TOS/EmuTOS: boot from this floppy, TOS runs
ATOSBOOT.PRG from \\AUTO, which starts the ATOS BIOS from TT-RAM; the ATOS
BIOS then boots ATOS from the hard disk (ACSI/IDE) by itself - no TOS hard
disk driver needed.  Usage: mk_atosboot_floppy.py OUT.ST ATOSBOOT.PRG ATOSBIOS.IMG [README]
"""
import struct, sys
out, prg, bios = sys.argv[1:4]
readme = open(sys.argv[4], "rb").read() if len(sys.argv) > 4 else b""
SEC, SPC, RES, FATS, ROOTS, TOTAL, SPF = 512, 2, 1, 2, 112, 1440, 5
img = bytearray(TOTAL * SEC)
bs = bytearray(SEC)
bs[0:2] = b"\x60\x38"; bs[2:8] = b"ATOSBT"; bs[8:11] = b"\x12\x34\x56"
struct.pack_into("<HBHBHHBHHH", bs, 11, SEC, SPC, RES, FATS, ROOTS, TOTAL, 0xF9, SPF, 9, 2)
img[0:SEC] = bs                                  # not executable (no 0x1234 sum)
fat = [0xFF9, 0xFFF] + [0] * 800
root_off = (RES + FATS * SPF) * SEC
data_off = root_off + ROOTS * 32
nextc = [2]
def alloc(n):
    first = nextc[0]
    for i in range(n):
        fat[first + i] = first + i + 1 if i + 1 < n else 0xFFF
    nextc[0] += n
    return first
def write(c, data):
    o = data_off + (c - 2) * SPC * SEC
    img[o:o + len(data)] = data
def ent(name, ext, attr, c, size):
    e = bytearray(32); e[0:8] = name.ljust(8).encode(); e[8:11] = ext.ljust(3).encode()
    e[11] = attr; struct.pack_into("<HH", e, 22, 0x6000, 0x5969)   # 12:00, 2024-11-09
    struct.pack_into("<H", e, 26, c); struct.pack_into("<I", e, 28, size)
    return bytes(e)
cb = SPC * SEC
auto = alloc(1)
files = [("ATOSBOOT", "PRG", open(prg, "rb").read()), ("ATOSBIOS", "IMG", open(bios, "rb").read())]
d = ent(".", "", 0x10, auto, 0) + ent("..", "", 0x10, 0, 0)
for n, x, data in files:
    c = alloc((len(data) + cb - 1) // cb); write(c, data); d += ent(n, x, 0x20, c, len(data))
write(auto, d)
r = ent("AUTO", "", 0x10, auto, 0)
if readme:
    c = alloc((len(readme) + cb - 1) // cb); write(c, readme); r += ent("CZYTAJ", "TXT", 0x20, c, len(readme))
img[root_off:root_off + len(r)] = r
fb = bytearray(SPF * SEC)
for i in range(0, len(fat), 2):
    a, b = fat[i], fat[i + 1] if i + 1 < len(fat) else 0
    j = i * 3 // 2
    if j + 2 < len(fb):
        fb[j] = a & 0xFF; fb[j + 1] = ((a >> 8) & 0x0F) | ((b & 0x0F) << 4); fb[j + 2] = b >> 4
for k in range(FATS):
    img[(RES + k * SPF) * SEC:(RES + (k + 1) * SPF) * SEC] = fb
open(out, "wb").write(img)
print("%s: %d clusters used" % (out, nextc[0] - 2))
