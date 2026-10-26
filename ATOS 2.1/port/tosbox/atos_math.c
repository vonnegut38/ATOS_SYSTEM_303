/* 32-bit multiply/divide for the EmuTOS code ATOS links in.
 *
 * EmuTOS is compiled with -mshort and -fleading-underscore: `int` is 16 bits
 * and the libgcc helpers it calls are spelled ___mulsi3/___divsi3 (three
 * underscores), while the stock m68k-elf libgcc only exports __mulsi3.  Both
 * facts broke the first version of this file:
 *
 *   - `(unsigned short)a * (unsigned short)b` is evaluated in a 16-bit int
 *     under -mshort, so the partial products were truncated
 *     (640*400 came out as 59392);
 *   - the divider was shifted RIGHT instead of walking the dividend from the
 *     MSB, so 100/7 gave 7 and 32000/80 gave 127.
 *
 * Everything below therefore uses explicit uint32_t arithmetic (identical on
 * every ABI) and the classic restoring division.  tests/test_atos_math.c
 * compares it against the host's native * and / on a few hundred thousand
 * pseudo-random pairs - a VDI test on the 68000 is worthless before that
 * passes, because VDI scales, transforms bitmaps (vr_trnfm) and divides by
 * font metrics through exactly these helpers.
 */
#include <stdint.h>

uint32_t __mulsi3(uint32_t a, uint32_t b)
{
    uint32_t a0 = a & 0xffffu, a1 = (a >> 16) & 0xffffu;
    uint32_t b0 = b & 0xffffu, b1 = (b >> 16) & 0xffffu;
    /* a1*b1 << 32 falls off a 32-bit result; the cross term wraps, which is
       exactly what a 32-bit product does. */
    return (a0 * b0) + ((a1 * b0 + a0 * b1) << 16);
}

/* Classic restoring division: shift the dividend bit by bit into the
   remainder and subtract whenever it fits.  Quotient in *q, remainder as the
   return value.  No multiply, no recursion, no ABI assumptions. */
static uint32_t udivmod32(uint32_t n, uint32_t d, uint32_t *q)
{
    uint32_t rem = 0u, quot = 0u;
    int i;
    if (d == 0u) { *q = 0u; return 0u; }
    for (i = 31; i >= 0; --i) {
        rem = (rem << 1) | ((n >> i) & 1u);
        if (rem >= d) { rem -= d; quot |= (uint32_t)1u << i; }
    }
    *q = quot;
    return rem;
}

uint32_t __udivsi3(uint32_t a, uint32_t b)
{
    uint32_t q;
    (void)udivmod32(a, b, &q);
    return q;
}

uint32_t __umodsi3(uint32_t a, uint32_t b)
{
    uint32_t q;
    return udivmod32(a, b, &q);
}

/* Signed forms: C semantics (truncation toward zero, remainder with the sign
   of the dividend), i.e. exactly what GCC's helpers are expected to do. */
/* Two's-complement magnitude without 64-bit arithmetic: 0 - (uint32_t)a is
   correct even for INT32_MIN (the magnitude is 0x80000000). */
static uint32_t magnitude(int32_t v)
{
    uint32_t u = (uint32_t)v;
    return (v < 0) ? (uint32_t)(0u - u) : u;
}

int32_t __divsi3(int32_t a, int32_t b)
{
    uint32_t q;
    (void)udivmod32(magnitude(a), magnitude(b), &q);
    return ((a < 0) != (b < 0)) ? -(int32_t)q : (int32_t)q;
}

int32_t __modsi3(int32_t a, int32_t b)
{
    uint32_t q, r;
    r = udivmod32(magnitude(a), magnitude(b), &q);
    return (a < 0) ? -(int32_t)r : (int32_t)r;
}
