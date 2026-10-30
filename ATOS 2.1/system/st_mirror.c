/*
 * st_mirror.c - exclusive ST mode: Shifter screen -> ET4000, and the ROM-gap
 * bus error helper.  Position-independent blob code (see include/st_mirror.h).
 *
 * Runs inside the VBL and bus error exceptions of whatever program owns the
 * machine, so it touches only: the Shifter registers (read), the ST screen
 * (read), the card and its VGA ports (write) and its own state in TT-RAM.
 * No libgcc (no division), no static pointers (the blob is not relocated).
 */
#include <stdint.h>
#include "st_mirror.h"

extern st_mirror_state_t *mstate_ptr;

#define SHIFTER_BASE_HI  (*(volatile uint8_t *)0xFFFF8201u)
#define SHIFTER_BASE_MID (*(volatile uint8_t *)0xFFFF8203u)
#define SHIFTER_RES      (*(volatile uint8_t *)0xFFFF8260u)
#define SHIFTER_PAL      ((volatile uint16_t *)0xFFFF8240u)

static void io_pause(void)
{
    __asm__ __volatile__("nop\n\tnop\n\tnop\n\tnop");
}

static void dac_set(st_mirror_state_t *m, unsigned index, unsigned r3, unsigned g3, unsigned b3)
{
    volatile uint8_t *io = m->io;
    io[0x3c8] = (uint8_t)index; io_pause();
    io[0x3c9] = m->dac[(r3 * 9u) & 63u]; io_pause();
    io[0x3c9] = m->dac[(g3 * 9u) & 63u]; io_pause();
    io[0x3c9] = m->dac[(b3 * 9u) & 63u]; io_pause();
}

/* ST palette -> card palette (entries 0..15); in high resolution only bit 0
   of colour 0 counts: set = white paper, black ink. */
static void palette_sync(st_mirror_state_t *m, unsigned res, int force)
{
    unsigned i;
    for (i = 0; i < 16u; ++i) {
        uint16_t c = (uint16_t)(SHIFTER_PAL[i] & 0x0777u);
        if (!force && c == m->pal[i])
            continue;
        m->pal[i] = c;
        if (res == 2u) {
            if (i == 0u) {
                unsigned w = (c & 1u) ? 7u : 0u;
                dac_set(m, 0u, w, w, w);
                dac_set(m, 1u, 7u - w, 7u - w, 7u - w);
            }
            continue;
        }
        dac_set(m, i, (c >> 8) & 7u, (c >> 4) & 7u, c & 7u);
    }
}

static void card_clear(st_mirror_state_t *m)
{
    volatile uint32_t *p = (volatile uint32_t *)(void *)m->card;
    uint32_t n = (ST_MIRROR_PITCH * ST_MIRROR_H) / 4u;
    while (n--)
        *p++ = 0;
}

/* Low resolution: 320x200x4 planes, every pixel doubled -> 640x400. */
static uint32_t mirror_low(st_mirror_state_t *m, const uint32_t *scr, int full)
{
    uint32_t *sh = (uint32_t *)(void *)m->shadow;
    volatile uint8_t *row = m->card + ST_MIRROR_TOP * ST_MIRROR_PITCH;
    const uint16_t *dbl = m->dbl;
    uint32_t written = 0;
    unsigned y, j;
    for (y = 0; y < 200u; ++y, row += 2u * ST_MIRROR_PITCH) {
        volatile uint32_t *c0 = (volatile uint32_t *)(void *)row;
        volatile uint32_t *c1 = (volatile uint32_t *)(void *)(row + ST_MIRROR_PITCH);
        for (j = 0; j < 20u; ++j, scr += 2, sh += 2, c0 += 4, c1 += 4) {
            uint32_t a = scr[0], b = scr[1];
            uint32_t d0, d1, d2, d3, v;
            if (!full && a == sh[0] && b == sh[1])
                continue;
            sh[0] = a; sh[1] = b;
            d0 = ((uint32_t)dbl[(a >> 24) & 0xffu] << 16) | dbl[(a >> 16) & 0xffu];
            d1 = ((uint32_t)dbl[(a >> 8) & 0xffu] << 16) | dbl[a & 0xffu];
            d2 = ((uint32_t)dbl[(b >> 24) & 0xffu] << 16) | dbl[(b >> 16) & 0xffu];
            d3 = ((uint32_t)dbl[(b >> 8) & 0xffu] << 16) | dbl[b & 0xffu];
            /* card group g (8 pixels) = byte g of every plane */
            v = (d0 & 0xff000000u) | ((d1 >> 8) & 0x00ff0000u) | ((d2 >> 16) & 0x0000ff00u) | (d3 >> 24);
            c0[0] = v; c1[0] = v;
            v = ((d0 << 8) & 0xff000000u) | (d1 & 0x00ff0000u) | ((d2 >> 8) & 0x0000ff00u) | ((d3 >> 16) & 0xffu);
            c0[1] = v; c1[1] = v;
            v = ((d0 << 16) & 0xff000000u) | ((d1 << 8) & 0x00ff0000u) | (d2 & 0x0000ff00u) | ((d3 >> 8) & 0xffu);
            c0[2] = v; c1[2] = v;
            v = ((d0 << 24) & 0xff000000u) | ((d1 << 16) & 0x00ff0000u) | ((d2 << 8) & 0x0000ff00u) | (d3 & 0xffu);
            c0[3] = v; c1[3] = v;
            ++written;
        }
    }
    return written;
}

/* Medium resolution: 640x200x2 planes, lines doubled -> 640x400. */
static uint32_t mirror_mid(st_mirror_state_t *m, const uint32_t *scr, int full)
{
    uint32_t *sh = (uint32_t *)(void *)m->shadow;
    volatile uint8_t *row = m->card + ST_MIRROR_TOP * ST_MIRROR_PITCH;
    uint32_t written = 0;
    unsigned y, j;
    for (y = 0; y < 200u; ++y, row += 2u * ST_MIRROR_PITCH) {
        volatile uint32_t *c0 = (volatile uint32_t *)(void *)row;
        volatile uint32_t *c1 = (volatile uint32_t *)(void *)(row + ST_MIRROR_PITCH);
        for (j = 0; j < 40u; ++j, ++scr, ++sh, c0 += 2, c1 += 2) {
            uint32_t a = *scr, v;
            if (!full && a == *sh)
                continue;
            *sh = a;
            v = (a & 0xff000000u) | ((a << 8) & 0x00ff0000u);
            c0[0] = v; c1[0] = v;
            v = ((a << 8) & 0xff000000u) | ((a << 16) & 0x00ff0000u);
            c0[1] = v; c1[1] = v;
            ++written;
        }
    }
    return written;
}

/* High resolution: 640x400x1, one card line per ST line. */
static uint32_t mirror_high(st_mirror_state_t *m, const uint32_t *scr, int full)
{
    uint32_t *sh = (uint32_t *)(void *)m->shadow;
    volatile uint32_t *c = (volatile uint32_t *)(void *)(m->card + ST_MIRROR_TOP * ST_MIRROR_PITCH);
    uint32_t written = 0, n;
    for (n = 0; n < 8000u; ++n, ++scr, ++sh, c += 4) {
        uint32_t a = *scr;
        if (!full && a == *sh)
            continue;
        *sh = a;
        c[0] = a & 0xff000000u;
        c[1] = (a << 8) & 0xff000000u;
        c[2] = (a << 16) & 0xff000000u;
        c[3] = (a << 24) & 0xff000000u;
        ++written;
    }
    return written;
}

void mirror_frame(void)
{
    st_mirror_state_t *m = mstate_ptr;
    uint32_t base;
    unsigned res;
    int full;

    if (!m || m->magic != ST_MIRROR_MAGIC)
        return;
    ++m->frames;
    if (++m->phase < m->every)
        return;
    m->phase = 0;
    ++m->mirrored;

    base = ((uint32_t)SHIFTER_BASE_HI << 16) | ((uint32_t)SHIFTER_BASE_MID << 8);
    res = SHIFTER_RES & 3u;
    if (res == 3u || base + 32000u > 0x00400000u)
        return;                         /* not a screen we can show */
    full = !m->valid || res != m->res;
    if (res != m->res) {
        card_clear(m);
        m->res = (uint8_t)res;
    }
    palette_sync(m, res, full);
    m->base = base;
    if (res == 0u)
        m->groups += mirror_low(m, (const uint32_t *)(uintptr_t)base, full);
    else if (res == 1u)
        m->groups += mirror_mid(m, (const uint32_t *)(uintptr_t)base, full);
    else
        m->groups += mirror_high(m, (const uint32_t *)(uintptr_t)base, full);
    m->valid = 1u;
}

/*
 * ---- bus error: reads from the empty ROM area ---------------------------
 * A TOS 1.x ROM sits at 0xFC0000-0xFEFFFF on an ST; with TOS elsewhere that
 * range is empty and a read faults.  Some programs only checksum it (Rick
 * Dangerous: add.w (a0)+,d1 over 0xFD0000..), so a read that returns 0 is
 * enough.  The faulting instruction is decoded for the common forms
 * "op <ea>,Dn" (MOVE, ADD, SUB, AND, OR, CMP) and TST with <ea> = (An),
 * (An)+, -(An), d16(An), abs.w, abs.l; anything else goes to the program's
 * own bus error handler as before.
 */
static uint32_t size_mask(unsigned size)
{
    return size == 0u ? 0xffu : (size == 1u ? 0xffffu : 0xffffffffu);
}

int mirror_buserr(uint32_t *regs, uint16_t *frame)
{
    st_mirror_state_t *m = mstate_ptr;
    uint16_t sr = frame[0], fv = frame[3], ssw, op;
    uint32_t pc = ((uint32_t)frame[1] << 16) | frame[2];
    uint32_t addr, len, mask, val;
    unsigned fmt = fv >> 12, mode, reg, size, dreg, kind;
    uint8_t ccr;

    if (!m || m->magic != ST_MIRROR_MAGIC)
        return 0;
    ++m->be_count;
    m->be_fmt = fv;
    if (fmt != 0xau && fmt != 0xbu)
        return 0;
    ssw = frame[5];
    addr = ((uint32_t)frame[8] << 16) | frame[9];
    m->be_ssw = ssw; m->be_addr = addr; m->be_pc = pc;
    /* DF = 1 (data fault), RW = 1 (read) */
    if (!(ssw & 0x0100u) || !(ssw & 0x0040u))
        return 0;
    if ((addr & 0x00ffffffu) < 0x00fc0000u || (addr & 0x00ffffffu) >= 0x00ff0000u)
        return 0;
    op = *(const uint16_t *)(uintptr_t)pc;
    m->be_op = op;
    mode = (op >> 3) & 7u;
    reg = op & 7u;
    dreg = (op >> 9) & 7u;
    kind = 0;                           /* 1 move 2 add/sub/or 3 and 4 cmp 5 tst */
    size = 0;
    switch (op >> 12) {
    case 0x1u: case 0x2u: case 0x3u:
        if (((op >> 6) & 7u) != 0u)
            return 0;                   /* only MOVE <ea>,Dn */
        size = (op >> 12) == 1u ? 0u : ((op >> 12) == 3u ? 1u : 2u);
        kind = 1;
        break;
    case 0x8u: case 0x9u: case 0xbu: case 0xcu: case 0xdu:
        if (((op >> 6) & 7u) > 2u)
            return 0;                   /* only <ea>,Dn forms */
        size = (op >> 6) & 3u;
        kind = (op >> 12) == 0xcu ? 3 : ((op >> 12) == 0xbu ? 4 : 2);
        break;
    case 0x4u:
        if ((op & 0xff00u) != 0x4a00u || ((op >> 6) & 3u) == 3u)
            return 0;
        size = (op >> 6) & 3u;
        kind = 5;
        break;
    default:
        return 0;
    }
    if (reg == 7u && (mode == 3u || mode == 4u))
        return 0;                       /* stack pointer forms: not ours */
    switch (mode) {
    case 2u: len = 2; break;
    case 3u: len = 2; regs[8 + reg] += size == 0u ? 1u : (size == 1u ? 2u : 4u); break;
    case 4u: len = 2; regs[8 + reg] -= size == 0u ? 1u : (size == 1u ? 2u : 4u); break;
    case 5u: len = 4; break;
    case 7u:
        if (reg == 0u) { len = 4; break; }
        if (reg == 1u) { len = 6; break; }
        return 0;
    default:
        return 0;
    }
    mask = size_mask(size);
    ccr = (uint8_t)(sr & 0x1fu);
    val = regs[dreg] & mask;
    switch (kind) {
    case 1: case 3:                     /* MOVE 0 / AND 0: Dn part = 0 */
        if (kind == 1 || kind == 3)
            regs[dreg] &= ~mask;
        ccr = (uint8_t)((ccr & 0x10u) | 0x04u);
        break;
    case 2: case 4:                     /* ADD/SUB/OR/CMP 0: Dn unchanged */
        ccr = (uint8_t)(ccr & ((op >> 12) == 0xdu || (op >> 12) == 0x9u ? 0x00u : 0x10u));
        if (!val) ccr |= 0x04u;
        if (val & ~(mask >> 1) & mask) ccr |= 0x08u;
        break;
    default:                            /* TST of 0 */
        ccr = (uint8_t)((ccr & 0x10u) | 0x04u);
        break;
    }
    frame[0] = (uint16_t)((sr & 0xffe0u) | ccr);
    pc += len;
    frame[1] = (uint16_t)(pc >> 16);
    frame[2] = (uint16_t)pc;
    ++m->be_done;
    return 1;
}
