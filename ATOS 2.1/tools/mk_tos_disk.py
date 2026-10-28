#!/usr/bin/env python3
"""Create the TOS world's C: - a small AHDI disk image with one GEM FAT16
partition - and copy TOS programs into its root.

    mk_tos_disk.py <out.img> [file ...] [--auto file ...]

The image is installed into the ATOS volume as \\SYSTEM\\TOSDISK.IMG, which
system/world.c serves to the world sector by sector.  Files are copied with
install_boot_sys.py (8.3 names, root directory; --auto puts them in \\AUTO).
"""
import argparse, pathlib, struct, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from create_ahdi_fat16_image import format_volume, write_sector, SECTOR  # noqa: E402

TOTAL = 65000          # ~31.7 MiB partition: 512-byte sectors, 16-bit sector count
SPC = 2

ap = argparse.ArgumentParser()
ap.add_argument("image", type=pathlib.Path)
ap.add_argument("files", nargs="*", type=pathlib.Path)
ap.add_argument("--auto", nargs="*", type=pathlib.Path, default=[])
ap.add_argument("--autorun", help="path on C: the desktop starts (EMUDESK.INF #Z), e.g. KOBOLD\\KOBOLD35.PRG")
ap.add_argument("--tree", action="append", default=[], metavar="DIR=HOSTDIR",
                help="copy a whole host directory tree to C:\\DIR (install_tree.py)")
a = ap.parse_args()

start = 1
with a.image.open("w+b") as img:
    img.truncate((start + TOTAL) * SECTOR)
    root = bytearray(SECTOR)
    off = 0x1C6
    root[off] = 1
    root[off + 1:off + 4] = b"GEM"
    struct.pack_into(">I", root, off + 4, start)
    struct.pack_into(">I", root, off + 8, TOTAL)
    struct.pack_into(">I", root, 0x1C2, start + TOTAL)
    csum = sum(struct.unpack(">256H", root)) & 0xFFFF
    # NOT 0x1234: an "executable" root sector would be run by the world's
    # blkdev_boot() - there is no boot code in it.
    struct.pack_into(">H", root, 510, (0x1235 - csum) & 0xFFFF)
    write_sector(img, 0, root)
    format_volume(img, start, TOTAL, SPC, b"TOS_C      ", 0x544F5301)
    # A GEM partition carries its size in the 16-bit BPB field (offset 19);
    # TOS/EmuTOS getbpb() reject a boot sector with only the 32-bit count
    # (measured: the world re-read LBA 1 and never mounted C:).
    img.seek(start * SECTOR)
    boot = bytearray(img.read(SECTOR))
    struct.pack_into("<H", boot, 19, TOTAL)
    struct.pack_into("<I", boot, 32, 0)
    write_sector(img, start, bytes(boot))

def put(path, extra):
    subprocess.run([sys.executable, str(HERE / "install_boot_sys.py"), str(a.image), str(path)] + extra,
                   check=True, stdout=subprocess.DEVNULL)

if a.autorun:
    name = a.autorun.upper().replace("/", "\\")
    gem = "00" if name.endswith((".TOS", ".TTP")) else "01"
    inf = ("#R 02\r\n"
           "#Z %s %s@\r\n"
           "#E 1A E0 00 00 60\r\n"
           "#W 00 00 02 06 26 0C 00 @\r\n#W 00 00 02 08 26 0C 00 @\r\n"
           "#W 00 00 02 0A 26 0C 00 @\r\n#W 00 00 02 0D 26 0C 00 @\r\n"
           "#M 00 00 00 FF C DISK C@ @\r\n#M 00 01 00 FF H ATOS H@ @\r\n"
           "#F FF 07 @ *.*@\r\n#N FF 07 @ *.*@\r\n#D FF 02 @ *.*@\r\n"
           "#Y 06 FF *.GTP@ @\r\n#G 06 FF *.APP@ @\r\n#G 06 FF *.PRG@ @\r\n"
           "#P 06 FF *.TTP@ @\r\n#F 06 FF *.TOS@ @\r\n"
           "#T 00 07 03 FF   TRASH@ @\r\n") % (gem, name if name[1:2] == ":" else "C:\\" + name)
    infp = a.image.with_name("EMUDESK.INF")
    infp.write_bytes(inf.encode("ascii"))
    a.files.append(infp)
for f in a.files:
    put(f, ["--root", "--data"])
for f in a.auto:
    put(f, ["--directory", "AUTO"])
for t in a.tree:
    d, _, host = t.partition("=")
    subprocess.run([sys.executable, str(HERE / "install_tree.py"), str(a.image), "\\" + d.upper(), host],
                   check=True, stdout=subprocess.DEVNULL)
print("created %s: C: %d KiB, %d files, %d in AUTO" % (a.image, TOTAL // 2, len(a.files), len(a.auto)))
