#!/usr/bin/env python3
"""Prepare the AHDI root sector of an ATOS disk image for a ROM TOS/EmuTOS.

1. hd_siz (0x1C2): older ATOS images had 0 there; TOS/EmuTOS then reject
   the whole partition table ("Non-ATARI root sector").  Set it to the image
   size in sectors.
2. TOS/EmuTOS run a root sector whose 256 words add up to 0x1234 as a hard
   disk driver.  The ATOS images had that checksum with no code in the sector,
   so booting the disk under a ROM TOS crashed (illegal instruction).  The
   ATOS BIOS does not need it (hw/acsi.c only reports it): make it
   non-executable.
Usage: root_nonexec.py IMAGE
"""
import os, struct, sys
p = sys.argv[1]
sectors = os.path.getsize(p) // 512
with open(p, "r+b") as f:
    root = bytearray(f.read(512))
    if struct.unpack_from(">I", root, 0x1C2)[0] == 0:
        struct.pack_into(">I", root, 0x1C2, sectors)
        print("hd_siz set to %d sectors" % sectors)
    if sum(struct.unpack(">256H", root)) & 0xFFFF == 0x1234:
        w = struct.unpack_from(">H", root, 510)[0]
        struct.pack_into(">H", root, 510, (w + 1) & 0xFFFF)
        print("root sector made non-executable")
    f.seek(0); f.write(root)
