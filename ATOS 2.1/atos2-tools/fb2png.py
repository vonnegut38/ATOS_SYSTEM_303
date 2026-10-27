#!/usr/bin/env python3
"""Convert a 1 bpp Atari ST framebuffer dump to PNG (no PIL)."""
import struct
import sys
import zlib

def png(path, width, height, rows):
    raw = b"".join(b"\x00" + r for r in rows)

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)

    hdr = struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", hdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    open(path, "wb").write(data)

def main():
    src, dst, w, h = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    data = open(src, "rb").read()
    stride = w // 8
    rows = []
    for y in range(h):
        line = data[y * stride:(y + 1) * stride]
        out = bytearray()
        for byte in line:
            for bit in range(7, -1, -1):
                v = 255 if (byte >> bit) & 1 else 0
                out += bytes((v, v, v))
        rows.append(bytes(out))
    png(dst, w, h, rows)

if __name__ == "__main__":
    main()
