/* STETEST.PRG - check of the exclusive ST mode's STE emulation (TOS.CFG
 * MACHINE=STE).  Low resolution, vertical bars of colours 0..15:
 *   - colours 1..15 are a red ramp (first 3 s), then a green ramp, in the
 *     4096-colour STE palette: 15 distinct steps (an ST shows only 8, so
 *     pairs of bars would look alike);
 *   - the screen lines are 168 bytes (336 pixels) and the STE fine scroll is
 *     8 pixels, so the first bar is 12 pixels wide instead of 20 and the tick
 *     drawn at source x = 168 appears at x = 160 (the screen middle).
 * It prints nothing: the picture is the test.
 * Any key ends it (in the exclusive mode Alt+F4 works as well). */
typedef unsigned long uint32_t;
typedef unsigned short uint16_t;
typedef unsigned char uint8_t;

#define LINE 168u
static uint8_t screen_buf[LINE * 200u + 512u];

static void put_px(uint8_t *scr, unsigned x, unsigned y, unsigned c)
{
    uint16_t *g = (uint16_t *)(void *)(scr + y * LINE + (x >> 4) * 8u);
    uint16_t bit = (uint16_t)(0x8000u >> (x & 15u));
    unsigned p;
    for (p = 0; p < 4u; ++p) {
        if (c & (1u << p)) g[p] |= bit; else g[p] &= (uint16_t)~bit;
    }
}

static uint8_t *scr;

static long setup(void)
{
    volatile uint8_t *v = (volatile uint8_t *)0xFFFF8200UL;
    volatile uint16_t *pal = (volatile uint16_t *)0xFFFF8240UL;
    uint32_t a = (uint32_t)scr;
    unsigned i;
    v[0x60] = 0;                        /* low resolution */
    v[0x01] = (uint8_t)(a >> 16);
    v[0x03] = (uint8_t)(a >> 8);
    v[0x0d] = (uint8_t)a;               /* STE: low byte of the screen address */
    v[0x0f] = 0;                        /* STE: no extra line width (168 = 160 + scroll fetch) */
    v[0x65] = 8;                        /* STE: fine scroll 8 pixels */
    pal[0] = 0x000;
    for (i = 1; i < 16u; ++i) {         /* STE nibble: bit 3 is the LSB */
        unsigned n = i, ste = ((n >> 1) & 7u) | ((n & 1u) << 3);
        pal[i] = (uint16_t)(ste << 8);
    }
    return 0;
}

static long green(void)
{
    volatile uint16_t *pal = (volatile uint16_t *)0xFFFF8240UL;
    unsigned i;
    for (i = 1; i < 16u; ++i) {
        unsigned ste = ((i >> 1) & 7u) | ((i & 1u) << 3);
        pal[i] = (uint16_t)(ste << 4);
    }
    return 0;
}

static long supexec(long (*f)(void))
{
    register long r __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.w #38,-(%%sp)\n\ttrap #14\n\taddq.l #6,%%sp"
                         : "=r"(r) : "r"(f) : "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}

static long cconin(void)
{
    register long r __asm__("d0");
    __asm__ __volatile__("move.w #1,-(%%sp)\n\ttrap #1\n\taddq.l #2,%%sp"
                         : "=r"(r) :: "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}

static void vsync(void)
{
    __asm__ __volatile__("move.w #37,-(%%sp)\n\ttrap #14\n\taddq.l #2,%%sp"
                         ::: "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}

int _tos_main(void)
{
    unsigned x, y, i;
    scr = (uint8_t *)(((uint32_t)screen_buf + 255u) & ~255u);
    for (i = 0; i < LINE * 200u; ++i)
        scr[i] = 0;
    for (y = 0; y < 200u; ++y) {
        unsigned bar = 0, w = 0;                /* bar = x / 20 without a division */
        for (x = 0; x < 336u; ++x) {
            put_px(scr, x, y, bar & 15u);
            if (++w == 20u) { w = 0; ++bar; }
        }
    }
    for (y = 90; y < 110u; ++y)         /* white tick at source x 168..169 */
        for (x = 168; x < 170u; ++x)
            put_px(scr, x, y, 15u);
    supexec(setup);
    for (i = 0; i < 150u; ++i)          /* 3 s red, then green */
        vsync();
    supexec(green);
    cconin();
    return 0;
}
