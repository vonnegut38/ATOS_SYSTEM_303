#!/usr/bin/env python3
"""mk_reloc.py ELF OUT.S - list the R_68K_32 sites of a program linked with
-Wl,-q (--emit-relocs) into a zero-terminated .reloc_table (see
system/unpack/unrar_runtime.S).  Sites in .app_header/.app_policy are left
out: the kernel reads those words as offsets.  Any other absolute relocation
type (16/8 bit) is an error - it cannot be fixed up at load time."""
import struct, sys
f = open(sys.argv[1], 'rb').read()
shoff, = struct.unpack('>I', f[32:36]); se, sn, shstr = struct.unpack('>HHH', f[46:52])
S = [struct.unpack('>IIIIIIIIII', f[shoff + i * se:shoff + i * se + 40]) for i in range(sn)]
def name(i): o = S[shstr][4] + S[i][0]; return f[o:f.index(b'\0', o)].decode()
skip = ('.app_header', '.app_policy', '.reloc_table')
sites, bad = [], []
for i, s in enumerate(S):
    if s[1] != 4: continue                      # SHT_RELA
    target = name(s[7])
    if target in skip or not (S[s[7]][2] & 2): continue   # not SHF_ALLOC
    for k in range(s[5] // 12):
        off, info, add = struct.unpack('>IIi', f[s[4] + k * 12:s[4] + k * 12 + 12])
        t = info & 255
        if t == 1: sites.append(off)
        elif t in (2, 3): bad.append((target, off, t))       # R_68K_16 / R_68K_8
if bad:
    sys.exit('absolute 16/8-bit relocations: %r' % bad[:8])
sites = sorted(set(sites))
with open(sys.argv[2], 'w') as o:
    o.write('    .section .reloc_table,"a"\n')
    for x in sites: o.write('    .long 0x%x\n' % x)
    o.write('    .long 0\n')
print('%d relocations' % len(sites))
