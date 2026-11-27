/* STESND.PRG - check of STE DMA sound in the exclusive ST mode: a looping
 * 25 kHz stereo buffer (a triangle of ~440 Hz left, ~660 Hz right) and an
 * LMC1992 master volume command written through the microwire the way STE
 * programs do it (wait for the mask to rotate, then to come back).  On ATOS
 * the sound goes to the ATOS Sound coprocessor.  Any key ends it.
 * STESNDM.PRG (-DSTESND_MONO): 12.5 kHz mono - ATOS Sound chunks with an odd
 * number of 16-bit frames (the last DATA piece not a multiple of 4 bytes). */
typedef unsigned long uint32_t;
typedef unsigned short uint16_t;
typedef unsigned char uint8_t;
typedef signed char int8_t;

#define FRAMES 2280u                    /* 40 periods of 57 / 20 periods of 114... */
static int8_t buf[FRAMES * 2u + 4u];

/* triangle without a division (68000: no libgcc here): step +-step per sample */
static void tri(int8_t *dst, unsigned stride, int step, unsigned n)
{
    unsigned i; int v = 0, d = step;
    for (i = 0; i < n; ++i) {
        dst[i * stride] = (int8_t)v;
        v += d;
        if (v >= 100) { v = 100; d = -step; }
        if (v <= -100) { v = -100; d = step; }
    }
}

static long start(void)
{
    volatile uint8_t *d = (volatile uint8_t *)0xFFFF8900UL;
    volatile uint16_t *mw = (volatile uint16_t *)0xFFFF8922UL;
    uint32_t a = (uint32_t)buf, e = a + FRAMES * 2u;
    d[0x01] = 0;
    d[0x03] = (uint8_t)(a >> 16); d[0x05] = (uint8_t)(a >> 8); d[0x07] = (uint8_t)a;
    d[0x0f] = (uint8_t)(e >> 16); d[0x11] = (uint8_t)(e >> 8); d[0x13] = (uint8_t)e;
#ifdef STESND_MONO
    d[0x21] = 0x81;                     /* 12.5 kHz mono: 250.3 frames a VBL, chunks of odd length */
#else
    d[0x21] = 2;                        /* 25 kHz, stereo */
#endif
    /* LMC1992 master volume -6 dB: 10 011 101110 */
    mw[1] = 0x07ff;
    mw[0] = (uint16_t)((2u << 9) | (3u << 6) | 34u);
    while (mw[1] == 0x07ff) ;
    while (mw[1] != 0x07ff) ;
    d[0x01] = 3;                        /* play, loop */
    return 0;
}
static long stop(void)
{
    *(volatile uint8_t *)0xFFFF8901UL = 0;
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

int _tos_main(void)
{
    tri(buf, 2u, 7, FRAMES);            /* left: 400/7 = 57 samples a period, ~439 Hz */
    tri(&buf[1], 2u, 11, FRAMES);       /* right: ~36 samples, ~690 Hz */
    supexec(start);
    cconin();
    supexec(stop);
    return 0;
}
