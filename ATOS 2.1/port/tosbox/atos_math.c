/* 32-bit multiply/divide for the EmuTOS code ATOS links in.
 *
 * EmuTOS is compiled with -fleading-underscore, so it asks for __mulsi3/__divsi3
 * as ___mulsi3/___divsi3 - symbols the stock m68k-elf libgcc does not define.
 * Rather than rebuild libgcc with EmuTOS's ABI, the two helpers live here (they
 * are only used on the 68000 path; 020+ code uses the long multiply).
 */
unsigned long __mulsi3(unsigned long a, unsigned long b)
{
    unsigned long lo = (unsigned short)a * (unsigned short)b;
    unsigned long cross = (unsigned short)(a >> 16) * (unsigned short)b +
                          (unsigned short)a * (unsigned short)(b >> 16);
    return lo + (cross << 16);
}

static unsigned long udivmod(unsigned long n, unsigned long d)
{
    unsigned long q = 0, bit = 1ul << 31;
    if (!d) return 0;
    while (bit && !(d & bit)) bit >>= 1;
    while (bit) {
        if (n >= d) { n -= d; q |= bit; }
        d >>= 1;
        bit >>= 1;
    }
    return q;
}

long __divsi3(long a, long b)
{
    unsigned long ua = (a < 0) ? -(unsigned long)a : (unsigned long)a;
    unsigned long ub = (b < 0) ? -(unsigned long)b : (unsigned long)b;
    unsigned long q = udivmod(ua, ub);
    return ((a < 0) != (b < 0)) ? -(long)q : (long)q;
}
