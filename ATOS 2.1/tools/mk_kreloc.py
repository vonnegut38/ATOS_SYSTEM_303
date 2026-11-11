#!/usr/bin/env python3
"""mk_kreloc.py KERNEL.ELF OUT.S [--verify]

Relocation table for moving the kernel's code to TT-RAM (linker/kernel-sys.ld,
system/kernel_entry.S).  Lists every R_68K_32 site in the loaded sections
(the kernel links with -Wl,-q); at boot each site whose VALUE lies in
[__kmove_start, __kmove_end] gets the move delta added (sites inside the moved
range are patched in the copy).  PC-relative references that cross the
boundary of the moved range cannot be fixed at run time: they are an error.

Encoding (.kreloc, words): n = 1..0x7FFE: site += 2n;  0x7FFF hi lo: site =
hi:lo;  0: end.  --verify regenerates and compares (two-pass link check)."""
import struct, sys
elf, out = sys.argv[1], sys.argv[2]
f = open(elf, 'rb').read()
shoff, = struct.unpack('>I', f[32:36]); se, sn, shstr = struct.unpack('>HHH', f[46:52])
S = [struct.unpack('>IIIIIIIIII', f[shoff + i * se:shoff + i * se + 40]) for i in range(sn)]
def name(i): o = S[shstr][4] + S[i][0]; return f[o:f.index(b'\0', o)].decode()
symtab = [i for i, s in enumerate(S) if s[1] == 2][0]
st = S[symtab]; strs = S[st[6]]
syms = []
for k in range(st[5] // 16):
    n, v, sz, inf, oth, sh = struct.unpack('>IIIBBH', f[st[4] + k * 16:st[4] + k * 16 + 16])
    syms.append((f[strs[4] + n:f.index(b'\0', strs[4] + n)].decode(), v, sh))
byname = {n: v for n, v, sh in syms if n}
lo, hi = byname['__kmove_start'], byname['__kmove_end']
skip = ('.kernel_header', '.kreloc')
sites, bad = [], []
for i, s in enumerate(S):
    if s[1] != 4: continue
    tgt = s[7]
    if name(tgt) in skip or not (S[tgt][2] & 2): continue
    base = S[tgt][3]
    for k in range(s[5] // 12):
        off, info, add = struct.unpack('>IIi', f[s[4] + k * 12:s[4] + k * 12 + 12])
        t = info & 255; sym = info >> 8
        site = off if off >= base else base + off      # -q: section offsets in ET_EXEC are addresses
        val = (syms[sym][1] + add) & 0xffffffff
        if t == 1:
            sites.append(site)
        elif t in (4, 5, 6):                            # PC32/PC16/PC8
            if (lo <= site < hi) != (lo <= val <= hi):
                bad.append((name(tgt), hex(site), hex(val), syms[sym][0]))
        elif t in (2, 3):
            if lo <= val <= hi:
                bad.append(('abs16/8', hex(site), hex(val), syms[sym][0]))
if bad:
    sys.exit('mk_kreloc: references that cannot be moved to TT-RAM: %r' % bad[:12])
sites = sorted(set(sites))
words, cur = [], 0
for x in sites:
    d = x - cur
    if 0 < d and not d & 1 and d // 2 <= 0x7FFE: words.append(d // 2)
    else: words += [0x7FFF, x >> 16, x & 0xffff]
    cur = x
words.append(0)
text = '    .section .kreloc,"a"\n' + ''.join('    .word 0x%x\n' % w for w in words)
if '--verify' in sys.argv:
    old = open(out).read()
    if old != text: sys.exit('mk_kreloc: pass 2 moved relocation sites - link is not stable')
    print('kreloc verified: %d sites, %d bytes, moved %d bytes' % (len(sites), 2 * len(words), hi - lo))
else:
    open(out, 'w').write(text)
    print('kreloc: %d sites, %d bytes' % (len(sites), 2 * len(words)))
