#!/usr/bin/env python3
"""Make the AHDI root sector of an ATOS disk image non-executable.

TOS/EmuTOS run a root sector whose 256 words add up to 0x1234 as a hard disk
driver.  The ATOS images had that checksum with no code in the sector, so a
ROM TOS/EmuTOS booting from the disk (ATOSBOOT.PRG in \\AUTO) crashed with an
illegal instruction.  The ATOS BIOS does not need it (hw/acsi.c only reports
it).  Usage: root_nonexec.py IMAGE
"""
import struct, sys
p = sys.argv[1]
with open(p, "r+b") as f:
    root = bytearray(f.read(512))
    s = sum(struct.unpack(">256H", root)) & 0xFFFF
    if s != 0x1234:
        print("root sector already non-executable (sum %04x)" % s); sys.exit(0)
    w = struct.unpack_from(">H", root, 510)[0]
    struct.pack_into(">H", root, 510, (w + 1) & 0xFFFF)
    f.seek(0); f.write(root)
    print("root sector made non-executable")
