/* TOSARG.PRG - the child in the launcher test.
 *
 * Started by TOSTASK.PRG through Pexec(0,...), so its command tail must be the
 * PASCAL string the parent passed ("\\5 ARG "), i.e. p_cmdlin[0] = 5 and the
 * text includes the leading blank.  GEMDOS hands the caller's tail to the new
 * basepage verbatim; the persona used to publish the program path or the raw
 * Pascal bytes instead.
 *
 * Published for the harness (LONG, big-endian):
 *   0x888 run counter          0x88C DONE 0x900D
 *   0x894 p_cmdlin length      0x898.. raw tail bytes
 * Exits with Pterm(7) so the parent can check that Pexec returns the child's
 * exit code (the loader returns tos_exit_code).
 */
typedef signed long int32_t;
typedef unsigned char uint8_t;
typedef unsigned long uintptr_t;
typedef unsigned long uint32_t;
typedef unsigned short uint16_t;
typedef short int16_t;

extern uint32_t tos_prg_basepage;

static uint32_t rd32(uint32_t a)
{
    uint32_t v;
    __asm__ __volatile__("move.l %1@,%0" : "=d"(v) : "a"((void *)a) : "memory");
    return v;
}
static void wr32(uint32_t a, uint32_t v)
{
    __asm__ __volatile__("move.l %1,%0@" : : "a"((void *)a), "d"(v) : "memory");
}
static void wr8(uint32_t a, uint8_t v)
{
    __asm__ __volatile__("move.b %1,%0@" : : "a"((void *)a), "d"((uint32_t)v) : "memory");
}
static void pterm(int16_t code)
{
    __asm__ __volatile__("move.w %0,-(%%sp)\n\t"
                         "move.w #0x4c,-(%%sp)\n\t"
                         "trap #1"
                         : : "r"((int32_t)code)
                         : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
    for (;;) {}
}

int _tos_main(void)
{
    uint8_t *bp = (uint8_t *)(uintptr_t)tos_prg_basepage;
    uint32_t n = bp ? (uint32_t)bp[0x80] : 0xFFu, k;

    wr32(0x88Cu, 0u);
    wr32(0x888u, rd32(0x888u) + 1u);
    wr32(0x894u, n);
    for (k = 0u; k < 16u; ++k)
        wr8(0x898u + k, (bp && k < n) ? (uint8_t)bp[0x81u + k] : (uint8_t)0u);
    wr32(0x88Cu, 0x900Du);
    pterm(7);
    return 0;
}
