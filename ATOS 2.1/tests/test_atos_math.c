/* Host differential test for port/tosbox/atos_math.c.
 *
 * The helpers exist because EmuTOS (compiled with -mshort) asks for
 * ___mulsi3/___divsi3, which the stock m68k-elf libgcc does not export.  The
 * first version of them was wrong in both directions (16-bit partial products
 * under -mshort, and a divider shifted the wrong way), and every VDI test on
 * the 68000 silently measured garbage until that was found.  This test
 * includes the real source, so the code under test is exactly the code linked
 * into EmuTOS.
 */
#include <stdio.h>
#include <stdint.h>
#include "../port/tosbox/atos_math.c"

static int fails;
static void check(int ok, const char *what, uint32_t got, uint32_t want)
{
    if (!ok) { printf("FAIL %s: got %lu want %lu\n", what,
                      (unsigned long)got, (unsigned long)want); ++fails; }
}
/* xorshift32: deterministic, no library, same sequence everywhere. */
static uint32_t rng = 0x1234abcdu;
static uint32_t next(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}

int main(void)
{
    unsigned i;
    /* The exact numbers from the review. */
    check(__mulsi3(640u, 400u) == 256000u, "640*400", __mulsi3(640u, 400u), 256000u);
    check(__mulsi3(300u, 300u) == 90000u, "300*300", __mulsi3(300u, 300u), 90000u);
    check(__udivsi3(100u, 7u) == 14u, "100/7", __udivsi3(100u, 7u), 14u);
    check(__udivsi3(640u, 8u) == 80u, "640/8", __udivsi3(640u, 8u), 80u);
    check(__udivsi3(32000u, 80u) == 400u, "32000/80", __udivsi3(32000u, 80u), 400u);
    check(__umodsi3(100u, 7u) == 2u, "100%7", __umodsi3(100u, 7u), 2u);
    check(__umodsi3(32000u, 80u) == 0u, "32000%80", __umodsi3(32000u, 80u), 0u);

    /* Edges that a bit-by-bit implementation usually gets wrong. */
    check(__mulsi3(0u, 0xffffffffu) == 0u, "0*max", __mulsi3(0u, 0xffffffffu), 0u);
    check(__mulsi3(0xffffffffu, 0xffffffffu) == 1u, "max*max", __mulsi3(0xffffffffu, 0xffffffffu), 1u);
    check(__udivsi3(0xffffffffu, 1u) == 0xffffffffu, "max/1", __udivsi3(0xffffffffu, 1u), 0xffffffffu);
    check(__udivsi3(1u, 0xffffffffu) == 0u, "1/max", __udivsi3(1u, 0xffffffffu), 0u);
    check(__udivsi3(0x80000000u, 2u) == 0x40000000u, "2^31/2", __udivsi3(0x80000000u, 2u), 0x40000000u);
    check(__udivsi3(7u, 0u) == 0u, "div by zero", __udivsi3(7u, 0u), 0u);

    /* Signed: C truncation semantics, remainder signed like the dividend. */
    check(__divsi3(-100, 7) == -14, "-100/7", (uint32_t)__divsi3(-100, 7), (uint32_t)-14);
    check(__divsi3(100, -7) == -14, "100/-7", (uint32_t)__divsi3(100, -7), (uint32_t)-14);
    check(__divsi3(-100, -7) == 14, "-100/-7", (uint32_t)__divsi3(-100, -7), 14u);
    check(__modsi3(-100, 7) == -2, "-100%7", (uint32_t)__modsi3(-100, 7), (uint32_t)-2);
    check(__modsi3(100, -7) == 2, "100%-7", (uint32_t)__modsi3(100, -7), 2u);

    /* Differential: 200000 random pairs against the host's native operators. */
    for (i = 0; i < 200000; ++i) {
        uint32_t a = next(), b = next() | 1u;       /* b odd: never zero */
        uint32_t p = a * b;
        if (__mulsi3(a, b) != p) { check(0, "random mul", __mulsi3(a, b), p); break; }
        if (__udivsi3(a, b) != a / b) { check(0, "random div", __udivsi3(a, b), a / b); break; }
        if (__umodsi3(a, b) != a % b) { check(0, "random mod", __umodsi3(a, b), a % b); break; }
        {
            int32_t sa = (int32_t)next(), sb = (int32_t)(next() | 1u);
            if (!(sa == INT32_MIN && sb == -1)) {    /* that division overflows */
                if (__divsi3(sa, sb) != sa / sb) { check(0, "signed div", (uint32_t)__divsi3(sa, sb), (uint32_t)(sa / sb)); break; }
                if (__modsi3(sa, sb) != sa % sb) { check(0, "signed mod", (uint32_t)__modsi3(sa, sb), (uint32_t)(sa % sb)); break; }
            }
        }
    }

    if (fails) { printf("ATOS_MATH: %d FAIL\n", fails); return 1; }
    printf("ATOS_MATH: ALL PASS (known values + 200000 random pairs)\n");
    return 0;
}
