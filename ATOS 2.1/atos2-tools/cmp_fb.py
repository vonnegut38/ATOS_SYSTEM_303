#!/usr/bin/env python3
"""Compare two 1 bpp framebuffer dumps numerically - never by eye.

Usage: cmp_fb.py a.bin b.bin [width] [height]

Prints: differing pixels (total and per-row max), white fraction per image, and
the rows that differ.  Exit code 0 when identical, 1 otherwise.
"""
import sys

width = int(sys.argv[3]) if len(sys.argv) > 3 else 640
height = int(sys.argv[4]) if len(sys.argv) > 4 else 400
stride = width // 8

def load(path):
    d = open(path, "rb").read()
    return [d[y * stride:(y + 1) * stride] for y in range(min(height, len(d) // stride))]

def popcount(rows):
    return sum(int.from_bytes(r, "big").bit_count() for r in rows)

a, b = load(sys.argv[1]), load(sys.argv[2])
rows = min(len(a), len(b))
total = 0
worst = (0, 0)
for y in range(rows):
    x = int.from_bytes(a[y], "big") ^ int.from_bytes(b[y], "big")
    n = x.bit_count()
    total += n
    if n > worst[0]:
        worst = (n, y)

px = rows * width
print("rows          : %d" % rows)
print("white a / b   : %.4f / %.4f" % (popcount(a[:rows]) / px, popcount(b[:rows]) / px))
print("differing px  : %d (%.4f%%)" % (total, 100.0 * total / px))
print("worst row     : %d with %d px" % (worst[1], worst[0]))
print("identical     : %s" % ("YES" if total == 0 else "NO"))
sys.exit(0 if total == 0 else 1)
