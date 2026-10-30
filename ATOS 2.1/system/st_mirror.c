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
#include "font8.h"

extern st_mirror_state_t *mstate_ptr;

/* Through the untranslated alias: in STE mode the Shifter page traps. */
#define HW8(a)           (*(volatile uint8_t *)(uintptr_t)ST_IO_ALIAS(a))
#define SHIFTER_BASE_HI  HW8(0xFF8201u)
#define SHIFTER_BASE_MID HW8(0xFF8203u)
#define SHIFTER_RES      HW8(0xFF8260u)
#define SHIFTER_PAL      ((volatile uint16_t *)(uintptr_t)ST_IO_ALIAS(0xFF8240u))

/* phystop ($42E): end of ST-RAM as the running TOS sees it */
static uint32_t st_phystop(void)
{
    uint32_t v;
    __asm__ __volatile__("move.l 0x42e.w,%0" : "=d"(v));
    return v;
}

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

static void mirror_dialog(st_mirror_state_t *m);

/*
 * ---- STE mode ------------------------------------------------------------
 * A Mega ST has no STE Shifter registers, no DMA sound and no enhanced
 * joystick ports.  In STE mode the PMMU maps their 256-byte I/O pages to RAM
 * pages (st_excl.c): programs read and write them at full speed, EmuTOS
 * finds a working 820D and DMA sound and reports an STE by itself.  Once a
 * frame ste_sync() hands the bytes the ST Shifter does have (screen base,
 * 50/60 Hz, resolution) to the hardware, refreshes the video counter
 * bytes and times the DMA sound, which makes no sound.  The mirror reads
 * screen address, line width, fine scroll and the 4096-colour palette from
 * the RAM page.  Limit: the video counter ($FF8205-09) reads the value of
 * the last VBL, so code that waits for the beam on it will not work.
 */
static const uint32_t dma_rate[4] = { 6258u, 12517u, 25033u, 50066u };

static uint32_t dma_reg24(volatile const uint8_t *d, unsigned off)
{
    return ((uint32_t)d[off] << 16) | ((uint32_t)d[off + 2u] << 8) | (d[off + 4u] & 0xfeu);
}

static void dma_tick(st_mirror_state_t *m)
{
    volatile uint8_t *d = m->dpage;
    uint32_t start, end, step;
    if (!(d[0x01u] & 1u)) {
        m->dma_on = 0;
        return;
    }
    start = dma_reg24(d, 0x03u);
    end = dma_reg24(d, 0x0fu);
    if (!m->dma_on) {
        m->dma_on = 1;
        m->dma_cur = start;
    }
    step = dma_rate[d[0x21u] & 3u] / 50u;
    if (!(d[0x21u] & 0x80u))
        step <<= 1;                             /* stereo: two bytes per sample */
    m->dma_cur += step;
    if (m->dma_cur >= end || m->dma_cur < start) {
        if (d[0x01u] & 2u)
            m->dma_cur = start;                 /* loop */
        else {
            d[0x01u] = (uint8_t)(d[0x01u] & ~1u);
            m->dma_cur = end;
            m->dma_on = 0;
        }
    }
    d[0x09u] = (uint8_t)(m->dma_cur >> 16);
    d[0x0bu] = (uint8_t)(m->dma_cur >> 8);
    d[0x0du] = (uint8_t)m->dma_cur;
}

/* Every VBL: RAM Shifter page -> real Shifter, video counter -> RAM page. */
static void ste_sync(st_mirror_state_t *m)
{
    volatile uint8_t *v = m->vpage;
    uint8_t b;
    b = v[0x0au];
    if (b != m->hw_sync) { m->hw_sync = b; HW8(0xFF820Au) = b; }
    b = v[0x60u];
    if (b != m->hw_res) { m->hw_res = b; HW8(0xFF8260u) = b; }
    b = v[0x01u];
    if (b != m->hw_hi) { m->hw_hi = b; HW8(0xFF8201u) = b; }
    b = v[0x03u];
    if (b != m->hw_mid) { m->hw_mid = b; HW8(0xFF8203u) = b; }
    v[0x05u] = HW8(0xFF8205u);
    v[0x07u] = HW8(0xFF8207u);
    v[0x09u] = HW8(0xFF8209u);
    /* microwire (LMC1992 volume/tone): the data register shifts out to zero
       in 16 us on an STE and programs wait for that; here the transfer ends
       by the next VBL (the mask register keeps its value, as after a full
       rotation) */
    m->dpage[0x22u] = 0;
    m->dpage[0x23u] = 0;
    dma_tick(m);
}

/* STE colour: 4 bits per gun, bit 3 is the LSB -> card DAC */
static void dac_set_ste(st_mirror_state_t *m, unsigned index, uint16_t c)
{
    volatile uint8_t *io = m->io;
    unsigned sh, n, v4;
    io[0x3c8] = (uint8_t)index; io_pause();
    for (sh = 8u;; sh -= 4u) {
        n = (c >> sh) & 0xfu;
        v4 = ((n & 7u) << 1) | (n >> 3);
        io[0x3c9] = m->dac[(v4 * 4u + (v4 >> 2)) & 63u]; io_pause();
        if (!sh) break;
    }
}

/* Low resolution with STE line width and fine scroll: each 16-pixel group
   takes its planes from two source groups shifted by hscroll. */
static uint32_t mirror_low_ste(st_mirror_state_t *m, uint32_t base, int full, unsigned lines)
{
    uint32_t *sh = (uint32_t *)(void *)m->shadow;
    volatile uint8_t *row = m->card + ST_MIRROR_TOP * ST_MIRROR_PITCH;
    const uint16_t *dbl = m->dbl;
    unsigned hs = m->vpage[0x65u] & 15u, y, j;
    uint32_t stride = 160u + 2u * m->vpage[0x0fu] + (hs ? 8u : 0u), written = 0;
    if (!hs && m->vpage[0x64u])
        hs = m->vpage[0x64u] & 15u;             /* 8264: scroll without the extra fetch */
    for (y = 0; y < lines; ++y, row += 2u * ST_MIRROR_PITCH, base += stride) {
        const uint16_t *src = (const uint16_t *)(uintptr_t)base;
        volatile uint32_t *c0 = (volatile uint32_t *)(void *)row;
        volatile uint32_t *c1 = (volatile uint32_t *)(void *)(row + ST_MIRROR_PITCH);
        for (j = 0; j < 20u; ++j, src += 4, sh += 2, c0 += 4, c1 += 4) {
            uint32_t p0 = src[0], p1 = src[1], p2 = src[2], p3 = src[3];
            uint32_t a, b, d0, d1, d2, d3, v;
            if (hs) {
                p0 = ((p0 << hs) | (src[4] >> (16u - hs))) & 0xffffu;
                p1 = ((p1 << hs) | (src[5] >> (16u - hs))) & 0xffffu;
                p2 = ((p2 << hs) | (src[6] >> (16u - hs))) & 0xffffu;
                p3 = ((p3 << hs) | (src[7] >> (16u - hs))) & 0xffffu;
            }
            a = (p0 << 16) | p1; b = (p2 << 16) | p3;
            if (!full && a == sh[0] && b == sh[1])
                continue;
            sh[0] = a; sh[1] = b;
            d0 = ((uint32_t)dbl[(a >> 24) & 0xffu] << 16) | dbl[(a >> 16) & 0xffu];
            d1 = ((uint32_t)dbl[(a >> 8) & 0xffu] << 16) | dbl[a & 0xffu];
            d2 = ((uint32_t)dbl[(b >> 24) & 0xffu] << 16) | dbl[(b >> 16) & 0xffu];
            d3 = ((uint32_t)dbl[(b >> 8) & 0xffu] << 16) | dbl[b & 0xffu];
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

static void mirror_frame_ste(st_mirror_state_t *m)
{
    volatile uint8_t *vp = m->vpage;
    uint32_t base = ((uint32_t)vp[0x01u] << 16) | ((uint32_t)vp[0x03u] << 8) | (vp[0x0du] & 0xfeu);
    unsigned res = vp[0x60u] & 3u, i, lines;
    int full = !m->valid || res != m->res;

    if (res == 3u)
        return;
    {   /* only lines inside ST-RAM: a read past its end is a bus error
           inside the program's VBL.  Line width and fine scroll make the STE
           picture longer than 32000 bytes; programs that split the screen
           (video counter written by a raster interrupt) set a width that
           would run off the end only below the split. */
        uint32_t stride = 160u + 2u * vp[0x0fu] + ((vp[0x65u] | vp[0x64u]) & 15u ? 8u : 0u);
        uint32_t top = st_phystop();
        if (top < 0x80000u || top > 0x00400000u)
            top = 0x00400000u;
        if (base < 0x800u || base + 160u + 8u > top || (res && base + 32000u > top))
            return;
        lines = 200u;
        while (lines && base + (lines - 1u) * stride + 168u > top)
            --lines;
    }
    if (res != m->res) {
        card_clear(m);
        m->res = (uint8_t)res;
    }
    m->base = base;
    if (res != 0u) {                            /* medium/high: as on the ST */
        for (i = 0; i < 32u; ++i)               /* the ST path reads the real palette */
            HW8(0xFF8240u + i) = vp[0x40u + i];
        palette_sync(m, res, full);
        if (res == 1u)
            m->groups += mirror_mid(m, (const uint32_t *)(uintptr_t)base, full);
        else
            m->groups += mirror_high(m, (const uint32_t *)(uintptr_t)base, full);
        m->valid = 1u;
        return;
    }
    for (i = 0; i < 16u; ++i) {
        uint16_t c = (uint16_t)(((uint16_t)vp[0x40u + 2u * i] << 8 | vp[0x41u + 2u * i]) & 0x0fffu);
        if (!full && c == m->spal[i])
            continue;
        m->spal[i] = c;
        dac_set_ste(m, i, c);
    }
    m->groups += mirror_low_ste(m, base, full, lines);
    m->valid = 1u;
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
    if (m->ste)
        ste_sync(m);
    if (++m->phase < m->every)
        return;
    m->phase = 0;
    ++m->mirrored;
    if (m->ste) {
        mirror_frame_ste(m);
        return;
    }

    base = ((uint32_t)SHIFTER_BASE_HI << 16) | ((uint32_t)SHIFTER_BASE_MID << 8);
    res = SHIFTER_RES & 3u;
    {
        uint32_t top = st_phystop();
        if (top < 0x80000u || top > 0x00400000u)
            top = 0x00400000u;
        if (res == 3u || base < 0x800u || base + 32000u > top)
            return;                     /* not a screen we can show */
    }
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

/* VBL tail: the mirror, then the Alt+F4 question if it was asked for. */
void mirror_post_frame(void)
{
    st_mirror_state_t *m = mstate_ptr;
    mirror_frame();
    if (m && m->magic == ST_MIRROR_MAGIC && m->quit_req)
        mirror_dialog(m);
}

/*
 * ---- Alt+F4: "End the game and return to ATOS?" -------------------------
 * The keyboard belongs to the program, so the hot key is spotted after the
 * program's own ACIA handler has taken the byte (mirror_acia).  The question
 * runs inside the VBL with every interrupt masked: the program stands still,
 * the YM is muted, the card shows the question, the ACIA is read directly.
 * N (or Esc) restores the sound, the palette and the picture and returns to
 * the program; Y reboots into ATOS.
 */
#define ACIA_CTRL (*(volatile uint8_t *)0xFFFFFC00u)
#define ACIA_DATA (*(volatile uint8_t *)0xFFFFFC02u)
#define YM_SEL    (*(volatile uint8_t *)0xFFFF8800u)
#define YM_DATA   (*(volatile uint8_t *)0xFFFF8802u)

/* IKBD packets: header byte -> bytes that follow (they are not keys) */
static unsigned ikbd_follow(uint8_t b)
{
    switch (b) {
    case 0xf6: return 7u;               /* status report */
    case 0xf7: return 5u;               /* absolute mouse */
    case 0xfc: return 6u;               /* time of day */
    case 0xfd: return 2u;               /* both joysticks */
    case 0xfe: case 0xff: return 1u;    /* joystick 0/1 */
    default:   return b >= 0xf8u ? 2u : 0u;   /* relative mouse */
    }
}

void mirror_acia(uint32_t status_before)
{
    st_mirror_state_t *m = mstate_ptr;
    uint8_t b;
    if (!m || m->magic != ST_MIRROR_MAGIC || !(status_before & 1u))
        return;
    /* A new byte already waiting would be lost by a read: leave it. */
    if (ACIA_CTRL & 1u)
        return;
    b = ACIA_DATA;                      /* the byte the handler just took */
    ++m->kb_bytes;
    if (m->kb_skip) { --m->kb_skip; return; }
    if (b >= 0xf6u) { m->kb_skip = (uint8_t)ikbd_follow(b); return; }
    if (b == 0x38u) m->kb_alt = 1u;             /* Alt down */
    else if (b == 0xb8u) m->kb_alt = 0u;        /* Alt up */
    else if (b == 0x3eu && m->kb_alt) m->quit_req = 1u;   /* F4 with Alt */
}

/* one text line, characters 16x16 (the 8x8 font doubled), colour 1 */
static void dialog_text(st_mirror_state_t *m, unsigned y, const char *t)
{
    unsigned n = 0, i, r, gx;
    while (t[n]) ++n;
    gx = (80u - 2u * n) / 2u;           /* 8-pixel groups from the left */
    for (i = 0; i < n; ++i) {
        const uint8_t *g = emutos_font8[(uint8_t)t[i]];
        for (r = 0; r < 16u; ++r) {
            uint16_t d = m->dbl[g[r >> 1]];
            volatile uint32_t *c = (volatile uint32_t *)(void *)
                (m->card + (y + r) * ST_MIRROR_PITCH + (gx + 2u * i) * 4u);
            c[0] = (uint32_t)(d >> 8) << 24;    /* plane 0 only: colour 1 */
            c[1] = (uint32_t)(d & 0xffu) << 24;
        }
    }
}

extern void mirror_reboot(void) __attribute__((noreturn));

static void mirror_dialog(st_mirror_state_t *m)
{
    uint16_t sr;
    uint8_t vol[3], skip = 0, b;
    unsigned i;
    int done = 0;

    __asm__ __volatile__("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) :: "memory");
    ++m->kb_dialogs;
    for (i = 0; i < 3u; ++i) {          /* mute the YM, keep its volumes */
        YM_SEL = (uint8_t)(8u + i); vol[i] = YM_SEL;
        YM_DATA = 0;
    }
    card_clear(m);
    dac_set(m, 0u, 0u, 0u, 0u);
    dac_set(m, 1u, 7u, 7u, 7u);
    dialog_text(m, 200u, "End the game and");
    dialog_text(m, 224u, "return to ATOS?");
    dialog_text(m, 264u, "Y = yes    N = no");

    while (!done) {
        if (!(ACIA_CTRL & 1u))
            continue;
        b = ACIA_DATA;
        if (skip) { --skip; continue; }
        if (b >= 0xf6u) { skip = (uint8_t)ikbd_follow(b); continue; }
        if (b == 0x15u || b == 0x2cu)           /* Y (or Z on a QWERTZ map) */
            mirror_reboot();
        if (b == 0x31u || b == 0x01u)           /* N or Esc */
            done = 1;
    }

    for (i = 0; i < 3u; ++i) {
        YM_SEL = (uint8_t)(8u + i);
        YM_DATA = vol[i];
    }
    m->quit_req = 0u;
    m->kb_alt = 0u;
    m->kb_skip = 0u;
    m->valid = 0u;                      /* next frame: picture and palette again */
    for (i = 0; i < 16u; ++i)
        m->spal[i] = 0xffffu;
    m->phase = m->every;
    __asm__ __volatile__("move.w %0,%%sr" :: "d"(sr) : "memory");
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
