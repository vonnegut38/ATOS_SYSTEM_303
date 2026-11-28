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

/* _hz_200 ($4BA): 200 Hz tick counter of the running TOS (diagnostics) */
static uint32_t hz200(void)
{
    uint32_t v;
    __asm__ __volatile__("move.l 0x4ba.w,%0" : "=d"(v));
    return v;
}

/* fine clock: 200 Hz ticks * 192 + MFP Timer C count (2.4576 MHz / 64) */
static uint32_t tnow(void)
{
    uint32_t h1, h2, d;
    do {
        h1 = hz200();
        d = HW8(0xFFFA23u);
        h2 = hz200();
    } while (h1 != h2);
    return h1 * 192u + (192u - (d ? d : 192u));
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
    uint32_t n = ((m->mode8 ? ST_MIRROR_PITCH8 : ST_MIRROR_PITCH) * ST_MIRROR_H) / 4u;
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
static void dialog_text(st_mirror_state_t *m, unsigned y, const char *t);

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

/* NatFeat call (Hatari): bytes of DMA sound, played by the emulator */
static void nf_sound(st_mirror_state_t *m, uint32_t src, uint32_t bytes, uint32_t rate, int stereo)
{
    register uint32_t d0 __asm__("d0");
    m->nfs[0] = src; m->nfs[1] = bytes; m->nfs[2] = rate; m->nfs[3] = stereo ? 1u : 0u;
    m->nfs[4] = m->mw_master; m->nfs[5] = m->mw_left; m->nfs[6] = m->mw_right;
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tclr.l -(%%sp)\n\t"
                         ".word 0x7301\n\tlea 12(%%sp),%%sp"
                         : "=d"(d0)
                         : "r"((uint32_t)(uintptr_t)m->nfs), "r"(m->nf_snd)
                         : "d1", "a0", "a1", "memory", "cc");
    ++m->snd_calls;
    m->snd_bytes += bytes;
    (void)d0;
}

/* Once a VBL: the DMA position advances by what it plays in one frame; with
   the NatFeat (Hatari) those bytes are handed over to be heard.  Loop mode
   reloads start/end at the end of the buffer, as the STE does. */
static void slv_apply(st_mirror_state_t *m, int scan);
static void asnd_clock(st_mirror_state_t *m);
static void asnd_push(st_mirror_state_t *m, uint32_t src, uint32_t bytes, uint32_t rate, int stereo);

/* STE: the DMA sound chip drives MFP Timer A's event input - one event at
   the end of every played frame - and programs count their buffers with it
   (Timer A in event-count mode, TACR = 8; Techno Ballroom waits for it before
   its first part ends).  The Mega ST has no such chip: the real Timer A never
   counts.  The mirror counts the frame ends (dma_tick) and, when Timer A is
   in event-count mode and enabled, runs the program's Timer A handler
   (vector 0x134) as the MFP would: a level-6 interrupt, format-0 frame. */
static void ta_call(uint32_t handler)
{
    __asm__ __volatile__(
        "move.w  #0x0134,-(%%sp)\n\t"   /* format 0, vector offset 0x134 */
        "pea     1f(%%pc)\n\t"
        "move.w  %%sr,-(%%sp)\n\t"
        "move.l  %0,-(%%sp)\n\t"
        "move.w  #0x2600,%%sr\n\t"      /* as taken: supervisor, IPL 6 */
        "rts\n"
        "1:"
        :: "a"(handler) : "memory", "cc");
}
/* One frame end.  Called at the moment it happens in dma_tick - after the
   next frame's start/end were latched, as on the STE - so a handler that
   queues the next buffer (Techno: 200-byte frames at 25 kHz, five per VBL,
   double-buffered and mixed in the handler) does it between two frames,
   not after all of them. */
static void ta_event(st_mirror_state_t *m)
{
    ++m->ta_ev;
    if ((HW8(0xFFFA19u) & 0x0fu) != 0x08u) {       /* not event-count mode */
        m->ta_cnt = 0;
        return;
    }
    if (!(HW8(0xFFFA07u) & HW8(0xFFFA13u) & 0x20u))
        return;                                     /* Timer A off or masked */
    if (!m->ta_cnt) {                               /* reload from the data register */
        m->ta_cnt = HW8(0xFFFA1Fu);
        if (!m->ta_cnt) m->ta_cnt = 256u;
    }
    if (--m->ta_cnt == 0) {
        uint32_t h;
        __asm__ __volatile__("move.l 0x134.w,%0" : "=d"(h));
        ++m->ta_fired;
        if (h) ta_call(h);
    }
}
static void asnd_flush(st_mirror_state_t *m);
static void dma_tick(st_mirror_state_t *m)
{
    volatile uint8_t *d = m->dpage;
    uint32_t start, end, rate, hz, frames, bytes;
    int stereo;
    if (!(d[0x01u] & 1u)) {
        if (m->dma_on) m->asnd_t_lo = m->asnd_t_hi = 0;   /* restart: new stream */
        m->dma_on = 0;
        return;
    }
    start = dma_reg24(d, 0x03u);
    end = dma_reg24(d, 0x0fu);
    if (end <= start)
        return;
    if (!m->dma_on) {
        m->dma_on = 1;
        m->dma_cur = start;
        m->dma_acc = 0;
    }
    rate = dma_rate[d[0x21u] & 3u];
    stereo = !(d[0x21u] & 0x80u);
    hz = (m->vpage[0x0au] & 2u) ? 50u : 60u;
    m->dma_acc += rate;
    frames = m->dma_acc / hz;
    m->dma_acc -= frames * hz;
    bytes = stereo ? frames * 2u : frames;
    if (m->dma_cur < start || m->dma_cur >= end)
        m->dma_cur = start;
    while (bytes) {
        uint32_t piece = end - m->dma_cur;
        if (piece > bytes)
            piece = bytes;
        if (piece) {
            if (m->asnd_id && m->asnd_state != 2u)      /* ATOS Sound (ESP32) */
                asnd_push(m, m->dma_cur, piece, rate, stereo);
            else if (m->nf_snd)                           /* Hatari only, without ATOS Sound */
                nf_sound(m, m->dma_cur, piece, rate, stereo);
        }
        m->dma_cur += piece;
        bytes -= piece;
        if (m->dma_cur >= end) {
            if (d[0x01u] & 2u) {                /* loop: the next buffer */
                start = dma_reg24(d, 0x03u);
                end = dma_reg24(d, 0x0fu);
                m->dma_cur = start;
                ta_event(m);                    /* end of frame: Timer A event (STE) */
                if (end <= start)
                    break;
            } else {
                d[0x01u] = (uint8_t)(d[0x01u] & ~1u);
                m->dma_cur = end;
                m->dma_on = 0;
                ta_event(m);
                break;
            }
        }
    }
    d[0x09u] = (uint8_t)(m->dma_cur >> 16);
    d[0x0bu] = (uint8_t)(m->dma_cur >> 8);
    d[0x0du] = (uint8_t)m->dma_cur;
    if (m->asnd_id && m->asnd_frames && ++m->asnd_vbls >= ST_ASND_VBLS) {
        m->asnd_vbls = 0;
        if (m->asnd_state == 1u && !m->asnd_t_lo && !m->asnd_t_hi)
            asnd_clock(m);                       /* a new stream after a stop */
        asnd_flush(m);
    }
}

/* ---- STE DMA sound -> ATOS Sound (ASND v1) ---------------------------------
   The Mega ST has no DMA sound chip: the program's sound buffer is read here
   once per VBL (dma_tick) and sent to the ATOS Sound coprocessor (ESP32) as
   one PCM sample per VBL, each scheduled to start where the previous one
   ends on the device's render clock - a gapless stream ~100 ms behind.
   Packets: 32-byte little-endian header, CRC-32 (PROTOCOL-v1.txt). */
static void asnd_put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void asnd_put32(uint8_t *p, uint32_t v)
{ p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t asnd_get32(const uint8_t *p)
{ return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint32_t asnd_bswap(uint32_t x)     /* no libgcc in the blob */
{
    __asm__("rol.w #8,%0\n\tswap %0\n\trol.w #8,%0" : "+d"(x) : : "cc");
    return x;
}
static uint32_t asnd_crc(st_mirror_state_t *m, uint32_t c, const uint8_t *p, uint32_t n)
{
    /* The tables are kept byte-swapped: slicing by 4 on a little-endian
       stream with a big-endian CPU, c kept byte-swapped (s) through the
       loop, a longword xored in as it is read and the swapped tables giving
       the next s directly.  The few odd bytes swap the table entry back. */
    const uint32_t (*ts)[256] = (const uint32_t (*)[256])m->asnd_crc;
    while (n && ((uintptr_t)p & 3u)) { c = (c >> 8) ^ asnd_bswap(ts[0][(c ^ *p++) & 255u]); --n; }
    if (n >= 4u) {
        const uint32_t *w = (const uint32_t *)(const void *)p;
        uint32_t s = asnd_bswap(c), k = n >> 2;
        do {
            s ^= *w++;
            s = ts[3][s >> 24] ^ ts[2][(s >> 16) & 255u] ^ ts[1][(s >> 8) & 255u] ^ ts[0][s & 255u];
        } while (--k);
        c = asnd_bswap(s);
        p = (const uint8_t *)(const void *)w; n &= 3u;
    }
    while (n--) c = (c >> 8) ^ asnd_bswap(ts[0][(c ^ *p++) & 255u]);
    return c;
}
/* CRC combine (zlib 1.2.12 method): crc(A|B) from crc(A), crc(B), len(B). */
static uint32_t asnd_mulp(uint32_t a, uint32_t b)
{
    uint32_t m = 1u << 31, p = 0;
    for (;;) {
        if (a & m) { p ^= b; if ((a & (m - 1u)) == 0) break; }
        m >>= 1;
        b = (b & 1u) ? (b >> 1) ^ 0xedb88320u : b >> 1;
    }
    return p;
}
static uint32_t asnd_combine(st_mirror_state_t *m, uint32_t c1, uint32_t c2, uint32_t len2)
{
    uint32_t p, k = 3u, n = len2;
    if (n != m->asnd_xlen) {               /* x^(8 len2): the same for every full DATA piece */
        p = 1u << 31;
        while (n) { if (n & 1u) p = asnd_mulp(m->asnd_x2n[k & 31u], p); n >>= 1; ++k; }
        m->asnd_xlen = len2; m->asnd_xp = p;
    }
    return asnd_mulp(m->asnd_xp, c1) ^ c2;
}
/* Transport: NF_ATOS_SOUND sub 1 (request, length, reply, capacity) -> reply
   length.  A real-hardware link (the coprocessor on the card / NetUSBee)
   replaces this function. */
/* ATOS030 card SPI (J_ESP): the packet with /CS active, READY, then the
   reply clocked in (header first, length at +20).  Same framing as ASND.SYS;
   the card's register page is mapped 1:1 in the exclusive PMMU tree. */
static uint8_t spi_byte(uint8_t b)
{
    uint32_t g = 20000u;
    CARD030_REG(CARD030_SPI_DATA) = b;
    while ((CARD030_REG(CARD030_SPI_CTL) & CARD030_SPI_BUSY) && --g) ;
    return CARD030_REG(CARD030_SPI_DATA);
}
static uint32_t asnd_spi_exchange(st_mirror_state_t *m, uint32_t len)
{
    uint8_t *q = m->asnd_req, *a = m->asnd_rep;
    uint32_t i, want = 32u, g;
    if (!(CARD030_REG(CARD030_SPI_CTL) & CARD030_SPI_PRESENT))
        return 0;
    CARD030_REG(CARD030_SPI_CTL) = 1u;
    for (i = 0; i < len; ++i)
        (void)spi_byte(q[i]);
    for (; i & 3u; ++i)
        (void)spi_byte(0);              /* pad to whole words (ESP32 SPI DMA); length is in the header */
    CARD030_REG(CARD030_SPI_CTL) = 0;
    for (g = 400000u; !(CARD030_REG(CARD030_SPI_CTL) & CARD030_SPI_READY); )
        if (!--g)
            return 0;
    CARD030_REG(CARD030_SPI_CTL) = 1u;
    for (i = 0; i < want; ++i) {
        a[i] = spi_byte(0xffu);
        if (i == 31u) {
            uint32_t plen = a[20] | a[21] << 8 | (uint32_t)a[22] << 16 | (uint32_t)a[23] << 24;
            if (a[0] != 'A' || a[1] != 'S' || a[2] != 'N' || a[3] != 'D' || plen > sizeof m->asnd_rep - 32u) {
                CARD030_REG(CARD030_SPI_CTL) = 0;
                return 0;
            }
            want = 32u + plen;
        }
    }
    CARD030_REG(CARD030_SPI_CTL) = 0;
    return want;
}

static uint32_t asnd_exchange(st_mirror_state_t *m, uint32_t len)
{
    register uint32_t d0 __asm__("d0");
    if (m->asnd_spi)
        return asnd_spi_exchange(m, len);
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tmove.l %3,-(%%sp)\n\t"
                         "move.l %4,-(%%sp)\n\tmove.l %5,-(%%sp)\n\tclr.l -(%%sp)\n\t"
                         ".word 0x7301\n\tlea 24(%%sp),%%sp"
                         : "=d"(d0)
                         : "r"((uint32_t)sizeof m->asnd_rep), "r"((uint32_t)(uintptr_t)m->asnd_rep),
                           "r"(len), "r"((uint32_t)(uintptr_t)m->asnd_req), "r"(m->asnd_id | 1u)
                         : "d1", "a0", "a1", "memory", "cc");
    return d0;
}
/* One command; the payload is already at asnd_req+32.  Returns the status
   (0 = AS_OK) or -1 when the transport or the reply is broken. */
static int asnd_cmd(st_mirror_state_t *m, uint32_t op, uint32_t n)
{
    uint8_t *q = m->asnd_req, *r = m->asnd_rep;
    uint32_t got, i, crc, st;
    for (i = 0; i < 32u; ++i) q[i] = 0;
    q[0] = 'A'; q[1] = 'S'; q[2] = 'N'; q[3] = 'D'; q[4] = 1;
    asnd_put16(q + 8, op); asnd_put16(q + 10, 32u);
    asnd_put32(q + 12, m->asnd_seq);
    asnd_put32(q + 16, op == 1u ? 0u : m->asnd_session);
    asnd_put32(q + 20, n);
    if (m->asnd_pre) {                     /* PCM CRC known: header part + combine */
        crc = ~asnd_crc(m, 0xffffffffu, q, 32u + n - m->asnd_pre);
        crc = asnd_combine(m, crc, m->asnd_pre_crc, m->asnd_pre);
        m->asnd_pre = 0;
    } else
        crc = ~asnd_crc(m, 0xffffffffu, q, 32u + n);
    asnd_put32(q + 28, crc);
    got = asnd_exchange(m, 32u + n);
    if (got < 36u || got > sizeof m->asnd_rep || r[0] != 'A' || r[1] != 'S' || r[2] != 'N' || r[3] != 'D' ||
        ((uint32_t)r[8] | ((uint32_t)r[9] << 8)) != op) {
        ++m->asnd_err; return -1;
    }
    ++m->asnd_seq;
    st = asnd_get32(r + 32);
    if (st) ++m->asnd_err;
    return (int)st;
}
static void asnd_clock(st_mirror_state_t *m)
{
    if (asnd_cmd(m, 0x0au, 0) == 0) {                 /* GET_CLOCK */
        m->asnd_t_lo = asnd_get32(m->asnd_rep + 36);
        m->asnd_t_hi = asnd_get32(m->asnd_rep + 40);
        m->asnd_rate = asnd_get32(m->asnd_rep + 44);
        if (!m->asnd_rate) m->asnd_rate = 44100u;
        {   uint32_t lo = m->asnd_t_lo + m->asnd_rate / 10u;   /* ~100 ms ahead */
            if (lo < m->asnd_t_lo) ++m->asnd_t_hi;
            m->asnd_t_lo = lo; }
        m->asnd_t_rem = 0;
    }
}
static int asnd_start(st_mirror_state_t *m)
{
    uint32_t i, k, c;
    if (m->asnd_state) return m->asnd_state == 1u;
    for (i = 0; i < 256u; ++i) {
        c = i;
        for (k = 0; k < 8u; ++k) c = (c >> 1) ^ ((0u - (c & 1u)) & 0xedb88320u);
        m->asnd_crc[0][i] = c;
    }
    for (i = 0; i < 256u; ++i)
        for (k = 1; k < 4u; ++k)
            m->asnd_crc[k][i] = (m->asnd_crc[k - 1u][i] >> 8) ^ m->asnd_crc[0][m->asnd_crc[k - 1u][i] & 255u];
    for (k = 0; k < 4u; ++k)                 /* byte-swapped for asnd_crc() */
        for (i = 0; i < 256u; ++i)
            m->asnd_crc[k][i] = asnd_bswap(m->asnd_crc[k][i]);
    m->asnd_xlen = 0xffffffffu;
    m->asnd_x2n[0] = 1u << 30;
    for (i = 1; i < 32u; ++i) m->asnd_x2n[i] = asnd_mulp(m->asnd_x2n[i - 1u], m->asnd_x2n[i - 1u]);
    m->asnd_gkey = 0xffffffffu;
    m->asnd_state = 2u;
    m->asnd_seq = 1u;
    if (m->params) ((volatile uint32_t *)(void *)(m->params + 0x50u))[3] = 2u;   /* failed until ready */
    if (asnd_cmd(m, 1u, 0) != 0) return 0;            /* HELLO */
    m->asnd_session = asnd_get32(m->asnd_rep + 16);
    m->asnd_seq = asnd_get32(m->asnd_rep + 36 + 12);
    if (!m->asnd_seq) m->asnd_seq = 1u;
    /* the exclusive mode owns the machine: start from an empty device */
    if (asnd_cmd(m, 0x0bu, 0) != 0) return 0;         /* RESET */
    m->asnd_session = asnd_get32(m->asnd_rep + 16);
    m->asnd_seq = 1u;
    asnd_clock(m);
    m->asnd_state = 1u;
    if (m->params) ((volatile uint32_t *)(void *)(m->params + 0x50u))[3] = 1u;
    return 1;
}
/* LMC1992 volume: master 0..40 and left/right 0..20 are 2 dB steps; the
   gain is applied to the samples (Q15). */
static const uint16_t asnd_db2[41] = {
    32767, 26028, 20675, 16422, 13045, 10362, 8231, 6538, 5193, 4125, 3277, 2603, 2067, 1642,
    1304, 1036, 823, 654, 519, 413, 328, 260, 207, 164, 130, 104, 82, 65, 52, 41, 33, 26, 21,
    16, 13, 10, 8, 7, 5, 4, 3 };
static uint32_t asnd_gain(unsigned master, unsigned side)
{
    unsigned steps = (40u - (master > 40u ? 40u : master)) + (20u - (side > 20u ? 20u : side));
    return steps > 40u ? 0u : asnd_db2[steps];
}
/* Append DMA bytes (signed 8-bit, L/R interleaved when stereo) to the chunk.
   Two 256-entry tables give the S16 little-endian value with the gain, one
   word store per sample. */
static void asnd_tables(st_mirror_state_t *m)
{
    uint32_t key = ((uint32_t)m->mw_master << 16) | ((uint32_t)m->mw_left << 8) | m->mw_right, i;
    uint32_t gl, gr;
    if (key == m->asnd_gkey) return;
    m->asnd_gkey = key;
    gl = asnd_gain(m->mw_master, m->mw_left); gr = asnd_gain(m->mw_master, m->mw_right);
    for (i = 0; i < 256u; ++i) {
        int32_t s8 = (int32_t)(int8_t)(uint8_t)i;
        uint16_t l = (uint16_t)((s8 * 256 * (int32_t)gl) >> 15), r = (uint16_t)((s8 * 256 * (int32_t)gr) >> 15);
        m->asnd_gl[i] = (uint16_t)((l << 8) | (l >> 8));
        m->asnd_gr[i] = (uint16_t)((r << 8) | (r >> 8));
    }
}
static void asnd_push(st_mirror_state_t *m, uint32_t src, uint32_t bytes, uint32_t rate, int stereo)
{
    const uint8_t *s = (const uint8_t *)(uintptr_t)src;
    uint32_t ch = stereo ? 2u : 1u, dbl = rate < 8000u ? 2u : 1u, i, room;
    uint16_t *o;
    if (m->asnd_frames && (m->asnd_ch != ch || m->asnd_src_rate != rate * dbl)) return;
    m->asnd_ch = ch; m->asnd_src_rate = rate * dbl;
    asnd_tables(m);
    o = (uint16_t *)(void *)(m->asnd_pcm + m->asnd_frames * ch * 2u);
    room = (uint32_t)(sizeof m->asnd_pcm) / (ch * 2u) - m->asnd_frames;
    if (ch == 2u) {
        uint32_t f = bytes / 2u;
        if (dbl == 2u) f *= 2u;
        if (f > room) f = room;
        if (dbl == 1u)
            for (i = 0; i < f; ++i) { o[0] = m->asnd_gl[s[0]]; o[1] = m->asnd_gr[s[1]]; o += 2; s += 2; }
        else
            for (i = 0; i + 1u < f; i += 2u) {
                uint16_t l = m->asnd_gl[s[0]], r = m->asnd_gr[s[1]];
                o[0] = l; o[1] = r; o[2] = l; o[3] = r; o += 4; s += 2;
            }
        m->asnd_frames += f & ~(dbl - 1u);
    } else {
        uint32_t f = bytes * dbl;
        if (f > room) f = room;
        if (dbl == 1u)
            for (i = 0; i < f; ++i) *o++ = m->asnd_gl[*s++];
        else
            for (i = 0; i + 1u < f; i += 2u) { uint16_t v = m->asnd_gl[*s++]; o[0] = v; o[1] = v; o += 2; }
        m->asnd_frames += f & ~(dbl - 1u);
    }
}
/* Every ST_ASND_VBLS VBLs: the collected bytes become one scheduled sample
   (BEGIN, DATA pieces of up to 4080 bytes, COMMIT).  Each PCM byte goes
   through the CRC once: the packet CRCs and the COMMIT CRC are combined. */
static void asnd_flush(st_mirror_state_t *m)
{
    uint8_t *p = m->asnd_req + 32;
    uint32_t bytes = m->asnd_frames * m->asnd_ch * 2u, id, i, crc = 0, adv, off;
    int st;
    if (!m->asnd_frames) return;
    m->asnd_frames = 0;
    if (!asnd_start(m)) return;
    for (i = 0; i < 24u; ++i) p[i] = 0;               /* LOAD_SAMPLE BEGIN */
    asnd_put16(p + 4, 1u); asnd_put16(p + 6, m->asnd_ch);
    asnd_put32(p + 8, m->asnd_src_rate); asnd_put32(p + 12, bytes / (m->asnd_ch * 2u));
    asnd_put32(p + 16, bytes);
    if (asnd_cmd(m, 3u, 24u) != 0) return;
    id = asnd_get32(m->asnd_rep + 36);
    for (off = 0; off < bytes; ) {                    /* DATA */
        uint32_t n = bytes - off > 4080u ? 4080u : bytes - off, pc;
        const uint32_t *src = (const uint32_t *)(const void *)(m->asnd_pcm + off);
        uint32_t *dst = (uint32_t *)(void *)(p + 12);
        asnd_put32(p, 1u); asnd_put32(p + 4, id); asnd_put32(p + 8, off);
        for (i = 0; i < n / 4u; ++i) dst[i] = src[i];
        for (i = n & ~3u; i < n; ++i)            /* mono, odd frame count: 2 bytes */
            p[12u + i] = m->asnd_pcm[off + i];
        pc = ~asnd_crc(m, 0xffffffffu, m->asnd_pcm + off, n);
        crc = off ? asnd_combine(m, crc, pc, n) : pc;
        m->asnd_pre = n; m->asnd_pre_crc = pc;
        if (asnd_cmd(m, 3u, 12u + n) != 0) return;
        off += n;
    }
    asnd_put32(p, 2u); asnd_put32(p + 4, id); asnd_put32(p + 8, crc);  /* COMMIT */
    if (asnd_cmd(m, 3u, 12u) != 0) return;
    for (i = 0; i < 32u; ++i) p[i] = 0;               /* PLAY at the next free frame */
    asnd_put32(p, id);
    asnd_put32(p + 8, m->asnd_t_lo); asnd_put32(p + 12, m->asnd_t_hi);
    asnd_put16(p + 16, 0xffffu);
    st = asnd_cmd(m, 5u, 32u);
    if (st == 13) {                                    /* E_LATE: the stream fell behind */
        ++m->asnd_late;
        asnd_clock(m);
        asnd_put32(p + 8, m->asnd_t_lo); asnd_put32(p + 12, m->asnd_t_hi);
        st = asnd_cmd(m, 5u, 32u);
    }
    if (st == 0) ++m->asnd_sent;
    m->asnd_t_rem += (bytes / (m->asnd_ch * 2u)) * m->asnd_rate;
    adv = m->asnd_t_rem / m->asnd_src_rate;
    m->asnd_t_rem -= adv * m->asnd_src_rate;
    {   uint32_t lo = m->asnd_t_lo + adv; if (lo < m->asnd_t_lo) ++m->asnd_t_hi; m->asnd_t_lo = lo; }
    /* samples from 8 VBLs ago have finished: unload them */
    if (m->asnd_ring[m->asnd_ri]) {
        asnd_put32(p, m->asnd_ring[m->asnd_ri]);
        (void)asnd_cmd(m, 4u, 4u);
    }
    m->asnd_ring[m->asnd_ri] = id;
    m->asnd_ri = (uint8_t)((m->asnd_ri + 1u) & 7u);
    if (m->params) {                       /* diagnostics: params +0x50 (debugger) */
        volatile uint32_t *dg = (volatile uint32_t *)(void *)(m->params + 0x50u);
        dg[0] = m->asnd_sent; dg[1] = m->asnd_err; dg[2] = m->asnd_late;
        dg[3] = m->asnd_state | (m->slv_hits << 8) | ((uint32_t)m->slv_done << 24);
    }
}

/* LMC1992 command shifted out through the microwire: the bits of the data
   register where the mask has ones, MSB first (address 10, command, value) */
static void microwire(st_mirror_state_t *m)
{
    volatile uint8_t *d = m->dpage;
    uint32_t data = ((uint32_t)d[0x22u] << 8) | d[0x23u];
    uint32_t mask = ((uint32_t)d[0x24u] << 8) | d[0x25u];
    uint32_t cmd = 0, bit, c, v;
    if (!data || !mask)
        return;
    for (bit = 0x8000u; bit; bit >>= 1)
        if (mask & bit)
            cmd = (cmd << 1) | ((data & bit) ? 1u : 0u);
    if (((cmd >> 9) & 3u) != 2u)
        return;
    c = (cmd >> 6) & 7u;
    v = cmd & 0x3fu;
    if (c == 3u) m->mw_master = (uint8_t)(v > 40u ? 40u : v);
    else if (c == 5u) m->mw_left = (uint8_t)(v > 20u ? 20u : v);
    else if (c == 4u) m->mw_right = (uint8_t)(v > 20u ? 20u : v);
}

/* Microwire transfer in two steps, on the VBL and on Timer C (200 Hz).  On
   an STE the data register shifts out to zero in 16 us while the mask
   register rotates once and ends where it started; programs wait for the
   data to clear, or for the mask to move and then to come back.  Step 1 (a
   write is pending): rotate the mask by one bit.  Step 2: rotate it back,
   take the command (microwire()) and clear the data register. */
static void mirror_mw_step(st_mirror_state_t *m)
{
    volatile uint8_t *d = m->dpage;
    uint16_t mask;
    if (!d) return;
    mask = (uint16_t)(((uint16_t)d[0x24u] << 8) | d[0x25u]);
    if (!m->mw_busy) {
        if (!d[0x22u] && !d[0x23u]) return;
        mask = (uint16_t)((mask << 1) | (mask >> 15));
        d[0x24u] = (uint8_t)(mask >> 8); d[0x25u] = (uint8_t)mask;
        m->mw_busy = 1u;
        return;
    }
    mask = (uint16_t)((mask >> 1) | (mask << 15));
    d[0x24u] = (uint8_t)(mask >> 8); d[0x25u] = (uint8_t)mask;
    m->mw_busy = 0u;
    microwire(m);
    d[0x22u] = 0;
    d[0x23u] = 0;
}

/* Every VBL: RAM Shifter page -> real Shifter, video counter -> RAM page. */
static void ste_sync(st_mirror_state_t *m)
{
    volatile uint8_t *v = m->vpage;
    uint8_t b;
    {
        uint32_t sb = ((uint32_t)v[0x01u] << 16) | ((uint32_t)v[0x03u] << 8) | v[0x0du];
        if (sb != m->last_base) { m->last_base = sb; ++m->flips; }
    }
    b = v[0x0au];
    if (b != m->hw_sync) { m->hw_sync = b; HW8(0xFF820Au) = b; }
    b = v[0x60u];
    if (b != m->hw_res) { m->hw_res = b; HW8(0xFF8260u) = b; }
    b = v[0x01u];
    if (b != m->hw_hi) { m->hw_hi = b; HW8(0xFF8201u) = b; }
    b = v[0x03u];
    if (b != m->hw_mid) { m->hw_mid = b; HW8(0xFF8203u) = b; }
    v[0x05u] = m->vc_mine[0] = HW8(0xFF8205u);
    v[0x07u] = m->vc_mine[1] = HW8(0xFF8207u);
    v[0x09u] = m->vc_mine[2] = HW8(0xFF8209u);
    /* With the DMA page trapped the microwire moves on the program's own
       reads (mirror_trap); a step here as well raced with them: rotated by
       the VBL and turned back by the next read, the mask never looked
       moved to the program's first wait.  The VBL then only applies the
       command (volume). */
    if (m->trap_on) microwire(m);
    else mirror_mw_step(m);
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

/* STE fine scroll: 8265 shifts and fetches one extra group per line,
   8264 shifts without the extra fetch. */
static uint32_t ste_stride(uint8_t lw, uint8_t r65, uint8_t r64, unsigned *hs)
{
    unsigned h = r65 & 15u;
    uint32_t stride = 160u + 2u * lw + (h ? 8u : 0u);
    if (!h && r64)
        h = r64 & 15u;
    *hs = h;
    return stride;
}

/* 16 pixels in 4 planes: every pixel's colour through map[] */
static void remap_group(const uint8_t *map, uint32_t *p)
{
    uint32_t q0 = 0, q1 = 0, q2 = 0, q3 = 0, bit;
    for (bit = 0x8000u; bit; bit >>= 1) {
        unsigned c = map[((p[0] & bit) ? 1u : 0u) | ((p[1] & bit) ? 2u : 0u) |
                         ((p[2] & bit) ? 4u : 0u) | ((p[3] & bit) ? 8u : 0u)];
        if (c & 1u) q0 |= bit;
        if (c & 2u) q1 |= bit;
        if (c & 4u) q2 |= bit;
        if (c & 8u) q3 |= bit;
    }
    p[0] = q0; p[1] = q1; p[2] = q2; p[3] = q3;
}

/* Low resolution with STE line width and fine scroll: each 16-pixel group
   takes its planes from two source groups shifted by hscroll.  ST lines
   y0..y0+n-1 from base; map (or 0) recolours them for the card palette. */
/* NatFeat call (Hatari): the host draws n lines from y0 */
static uint32_t nf_mirror(st_mirror_state_t *m, unsigned y0, unsigned n, uint32_t base,
                          uint32_t stride, unsigned hs, const uint8_t *map)
{
    register uint32_t d0 __asm__("d0");
    unsigned i;
    m->nfp[0] = base; m->nfp[1] = stride; m->nfp[2] = hs; m->nfp[3] = y0;
    m->nfp[4] = n; m->nfp[5] = (uint32_t)(uintptr_t)m->card; m->nfp[6] = ST_MIRROR_PITCH;
    m->nfp[7] = ST_MIRROR_TOP;
    for (i = 0; i < 16u; ++i)
        m->nfmap[i] = map ? map[i] : (uint8_t)i;
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tclr.l -(%%sp)\n\t"
                         ".word 0x7301\n\tlea 12(%%sp),%%sp"
                         : "=d"(d0)
                         : "r"((uint32_t)(uintptr_t)m->nfp), "r"(m->nf_mir)
                         : "d1", "a0", "a1", "memory", "cc");
    return d0;
}

/* 256-colour mode, NatFeat sub-call 1: low resolution lines y0.. with the
   per-line colour maps (lband/bmap); sub-call 2: medium/high resolution
   with palette indices 0..15 */
static uint32_t nf_call8(st_mirror_state_t *m, uint32_t sub)
{
    register uint32_t d0 __asm__("d0");
    /* NatFeats: the sub-call number sits in the low bits of the id */
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tclr.l -(%%sp)\n\t"
                         ".word 0x7301\n\tlea 12(%%sp),%%sp"
                         : "=d"(d0)
                         : "r"((uint32_t)(uintptr_t)m->nfq), "r"(m->nf_mir | sub)
                         : "d1", "a0", "a1", "memory", "cc");
    return d0;
}

static uint32_t nf_low8(st_mirror_state_t *m, unsigned y0, unsigned n, uint32_t base,
                        uint32_t stride, unsigned hs)
{
    m->nfq[0] = base; m->nfq[1] = stride; m->nfq[2] = hs; m->nfq[3] = y0;
    m->nfq[4] = n; m->nfq[5] = (uint32_t)(uintptr_t)m->card; m->nfq[6] = ST_MIRROR_PITCH8;
    m->nfq[7] = ST_MIRROR_TOP;
    m->nfq[8] = (uint32_t)(uintptr_t)m->lband; m->nfq[9] = (uint32_t)(uintptr_t)m->bmap;
    return nf_call8(m, 1u);
}

static uint32_t nf_midhigh8(st_mirror_state_t *m, uint32_t base, unsigned res)
{
    m->nfq[0] = base; m->nfq[1] = res; m->nfq[5] = (uint32_t)(uintptr_t)m->card;
    m->nfq[6] = ST_MIRROR_PITCH8; m->nfq[7] = ST_MIRROR_TOP;
    return nf_call8(m, 2u);
}

/* colour cache: card index 0 stays black (cleared card, borders) */
static void col_reset(st_mirror_state_t *m)
{
    uint32_t *p = (uint32_t *)(void *)m->c_idx;
    unsigned i;
    for (i = 0; i < sizeof m->c_idx / 4u; ++i)
        p[i] = 0;
    m->c_used = 1u;
    m->c_flush = 0u;
    dac_set(m, 0u, 0u, 0u, 0u);
}

static unsigned col_index(st_mirror_state_t *m, uint16_t c)
{
    unsigned v;
    c &= 0x0fffu;
    v = m->c_idx[c];
    if (v)
        return v;
    if (m->c_used >= 256u) {            /* full: start again next frame */
        m->c_flush = 1u;
        return 0u;
    }
    v = m->c_used++;
    m->c_idx[c] = (uint16_t)v;
    dac_set_ste(m, v, c);
    return v;
}

/* bands of the last full frame -> bmap/lband (one band = VBL palette) */
static void bands_build(st_mirror_state_t *m, const uint16_t *vbl_pal)
{
    unsigned n = m->ab_n, b, c, y, nb = 0;
    if (!n) {
        for (c = 0; c < 16u; ++c)
            m->bmap[c] = (uint8_t)col_index(m, vbl_pal[c]);
        for (y = 0; y < 200u; ++y)
            m->lband[y] = 0;
        return;
    }
    for (b = 0; b < n; ++b)
        for (c = 0; c < 16u; ++c)
            m->bmap[b * 16u + c] = (uint8_t)col_index(m, m->ab_pal[b][c]);
    for (y = 0; y < 200u; ++y) {
        while (nb + 1u < n && m->ab_line[nb + 1u] <= y)
            ++nb;
        m->lband[y] = (uint8_t)nb;
    }
}

static uint32_t mirror_low_ste(st_mirror_state_t *m, unsigned y0, unsigned n, uint32_t base,
                               uint32_t stride, unsigned hs, int full, const uint8_t *map)
{
    if (m->nf_mir)
        return nf_mirror(m, y0, n, base, stride, hs, map);
    {
    uint32_t *sh = (uint32_t *)(void *)m->shadow + y0 * 40u;
    volatile uint8_t *row = m->card + (ST_MIRROR_TOP + 2u * y0) * ST_MIRROR_PITCH;
    const uint16_t *dbl = m->dbl;
    unsigned y, j;
    uint32_t written = 0;
    for (y = 0; y < n; ++y, row += 2u * ST_MIRROR_PITCH, base += stride) {
        const uint16_t *src = (const uint16_t *)(uintptr_t)base;
        volatile uint32_t *c0 = (volatile uint32_t *)(void *)row;
        volatile uint32_t *c1 = (volatile uint32_t *)(void *)(row + ST_MIRROR_PITCH);
        for (j = 0; j < 20u; ++j, src += 4, sh += 2, c0 += 4, c1 += 4) {
            uint32_t p[4];
            uint32_t a, b, d0, d1, d2, d3, v;
            p[0] = src[0]; p[1] = src[1]; p[2] = src[2]; p[3] = src[3];
            if (hs) {
                p[0] = ((p[0] << hs) | (src[4] >> (16u - hs))) & 0xffffu;
                p[1] = ((p[1] << hs) | (src[5] >> (16u - hs))) & 0xffffu;
                p[2] = ((p[2] << hs) | (src[6] >> (16u - hs))) & 0xffffu;
                p[3] = ((p[3] << hs) | (src[7] >> (16u - hs))) & 0xffffu;
            }
            if (map)
                remap_group(map, p);
            a = (p[0] << 16) | p[1]; b = (p[2] << 16) | p[3];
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
}

/*
 * ---- STE split screens (Timer B) ----------------------------------------
 * Demos and games put a status panel under the picture by writing the video
 * counter from a Timer B handler: from the next line on the Shifter shows
 * another address, often with another line width, fine scroll and palette.
 * The RAM Shifter page keeps only the last value of each register, so the
 * Timer B hook notes the first such write of every frame: the line (from the
 * real Shifter's counter, which runs on regardless), the new address and
 * registers, the palette before and after.  The card has one 16-colour
 * palette: the panel is drawn with the nearest colours of the picture above.
 */
static uint16_t ste_lin(uint16_t c, unsigned sh)
{
    unsigned n = (c >> sh) & 0xfu;
    return (uint16_t)(((n & 7u) << 1) | (n >> 3));
}

/* map[i] = card colour (of have[]) nearest to want[i]; 1 if not identity */
static int palette_map(const uint16_t *want, const uint16_t *have, uint8_t *map)
{
    unsigned i, j;
    int remap = 0;
    for (i = 0; i < 16u; ++i) {
        uint32_t best = 0xffffffffu;
        unsigned bj = i;
        if (want[i] == have[i]) { map[i] = (uint8_t)i; continue; }
        for (j = 0; j < 16u; ++j) {
            int dr = (int)ste_lin(want[i], 8u) - (int)ste_lin(have[j], 8u);
            int dg = (int)ste_lin(want[i], 4u) - (int)ste_lin(have[j], 4u);
            int db = (int)ste_lin(want[i], 0u) - (int)ste_lin(have[j], 0u);
            uint32_t d = (uint32_t)(dr * dr * 3 + dg * dg * 4 + db * db * 2);
            if (d < best) { best = d; bj = j; }
        }
        map[i] = (uint8_t)bj;
        if (bj != i) remap = 1;
    }
    return remap;
}

static uint32_t hw_counter(void)
{
    return ((uint32_t)HW8(0xFF8205u) << 16) | ((uint32_t)HW8(0xFF8207u) << 8) | HW8(0xFF8209u);
}

void mirror_tb_pre(void)
{
    st_mirror_state_t *m = mstate_ptr;
    volatile uint8_t *v;
    const volatile uint16_t *pal;
    unsigned i;
    if (!m || m->magic != ST_MIRROR_MAGIC || !m->ste)
        return;
    v = m->vpage;
    /* The video counter in the RAM page was read at the VBL, at the top of
       the frame.  A Timer B handler that waits for it to move on (Dynamite:
       until the low byte is not 0) sat there for ever with every interrupt
       masked - it only seemed to work while the VBL took long enough for
       the beam to be in the picture when it was read.  Read it again here,
       unless the program has put its own value there since. */
    if (v[0x05u] == m->vc_mine[0] && v[0x07u] == m->vc_mine[1] && v[0x09u] == m->vc_mine[2]) {
        v[0x05u] = m->vc_mine[0] = HW8(0xFF8205u);
        v[0x07u] = m->vc_mine[1] = HW8(0xFF8207u);
        v[0x09u] = m->vc_mine[2] = HW8(0xFF8209u);
        /* Here the counter stands still while the handler runs; on the STE
           a low byte of 0 (every 8th line of a 256-aligned screen) lasts
           one word fetch.  Show the next one: 2 bytes on. */
        if (!v[0x09u])
            v[0x09u] = m->vc_mine[2] = 2u;
    }
    if (m->tb_done && !m->mode8)
        return;
    ++m->tb_calls;
    m->tb_cnt = hw_counter();
    m->tb_vc[0] = v[0x05u]; m->tb_vc[1] = v[0x07u]; m->tb_vc[2] = v[0x09u];
    pal = (const volatile uint16_t *)(const volatile void *)(v + 0x40u);
    for (i = 0; i < 16u; ++i)
        m->tb_pal[i] = pal[i];
}

/* 256-colour mode: the ST line the beam is on (from the real counter) */
static int tb_line(st_mirror_state_t *m, uint32_t *out)
{
    uint32_t base, d, line, stride = 160u, line0 = 0;
    unsigned k, hs;
    for (k = 0; k < 3u; ++k) {
        if (k == 0u) {
            if (!m->sp.valid)
                continue;
            base = m->sp.addr; line0 = m->sp.line;
            stride = ste_stride(m->sp.lw, m->sp.hs, m->sp.hs4, &hs);
        } else {
            base = k == 1u ? (((uint32_t)m->hw_hi << 16) | ((uint32_t)m->hw_mid << 8)) : m->hw_base_prev;
            line0 = 0; stride = 160u;
        }
        if (m->tb_cnt < base)
            continue;
        d = m->tb_cnt - base;
        for (line = line0; d >= stride && line < 201u; d -= stride)
            ++line;
        if (line > 200u)
            continue;
        *out = line;
        return 1;
    }
    return 0;
}

/* 256-colour mode: a Timer B handler that changed the palette starts a band */
static void tb_band(st_mirror_state_t *m)
{
    const volatile uint16_t *pal = (const volatile uint16_t *)(const volatile void *)(m->vpage + 0x40u);
    uint16_t *last;
    uint32_t line;
    unsigned i, same = 1;
    if (!m->b_n) {
        m->b_line[0] = 0;
        for (i = 0; i < 16u; ++i)
            m->b_pal[0][i] = (uint16_t)(m->tb_pal[i] & 0x0fffu);
        m->b_n = 1u;
    }
    last = m->b_pal[m->b_n - 1u];
    for (i = 0; i < 16u; ++i)
        if ((uint16_t)(pal[i] & 0x0fffu) != last[i]) { same = 0; break; }
    if (same || !tb_line(m, &line) || line >= 200u)
        return;
    if (line <= m->b_line[m->b_n - 1u]) {
        if (m->b_n == 1u)
            return;                         /* still above line 0: VBL palette */
    } else if (m->b_n < ST_MB_MAX) {
        m->b_line[m->b_n] = (uint16_t)line;
        last = m->b_pal[m->b_n++];
    } else {
        ++m->b_over;
        return;
    }
    for (i = 0; i < 16u; ++i)
        last[i] = (uint16_t)(pal[i] & 0x0fffu);
}

static void tb_split(st_mirror_state_t *m);

void mirror_tc_post(void)
{
    st_mirror_state_t *m = mstate_ptr;
    if (!m || m->magic != ST_MIRROR_MAGIC || !m->ste || m->trap_on)
        return;
    mirror_mw_step(m);
}

void mirror_tb_post(void)
{
    st_mirror_state_t *m = mstate_ptr;
    if (!m || m->magic != ST_MIRROR_MAGIC || !m->ste)
        return;
    if (!m->tb_done)
        tb_split(m);
    if (m->mode8)
        tb_band(m);
}

static void tb_split(st_mirror_state_t *m)
{
    volatile uint8_t *v;
    const volatile uint16_t *pal;
    uint32_t base, d, line;
    unsigned i, k;
    v = m->vpage;
    if (v[0x05u] == m->tb_vc[0] && v[0x07u] == m->tb_vc[1] && v[0x09u] == m->tb_vc[2])
        return;                                 /* the counter was not written */
    m->tb_done = 1u;
    /* the line from the real counter: the base this frame started with is
       the one given at the last VBL or, if that came too late, the one before */
    for (k = 0; k < 2u; ++k) {
        base = k ? m->hw_base_prev : (((uint32_t)m->hw_hi << 16) | ((uint32_t)m->hw_mid << 8));
        if (m->tb_cnt < base)
            continue;
        d = m->tb_cnt - base;
        if (d >= 200u * 160u)
            continue;
        for (line = 0; d >= 160u; d -= 160u)
            ++line;
        if (line == 0u)
            return;
        m->sp.line = (uint16_t)line;
        m->sp.addr = ((uint32_t)v[0x05u] << 16) | ((uint32_t)v[0x07u] << 8) | (v[0x09u] & 0xfeu);
        m->sp.lw = v[0x0fu]; m->sp.hs = v[0x65u]; m->sp.hs4 = v[0x64u];
        pal = (const volatile uint16_t *)(const volatile void *)(v + 0x40u);
        for (i = 0; i < 16u; ++i) {
            m->sp.pal[i] = (uint16_t)(pal[i] & 0x0fffu);
            m->sp.tpal[i] = (uint16_t)(m->tb_pal[i] & 0x0fffu);
        }
        m->sp.valid = 1u;
        ++m->tb_splits;
        return;
    }
}

/* VBL: the split of the frame that just ended becomes the one to mirror */
static void split_frame_end(st_mirror_state_t *m)
{
    uint32_t *d = (uint32_t *)(void *)&m->act;
    const uint32_t *s = (const uint32_t *)(const void *)&m->sp;
    unsigned i;
    if (m->sp.valid) {
        for (i = 0; i < sizeof(st_split_t) / 4u; ++i)
            d[i] = s[i];
        m->act_age = 0u;
    } else if (m->act.valid && ++m->act_age > 8u)
        m->act.valid = 0u;      /* no split for 8 frames: one picture again */
    if (m->b_n) {               /* 256-colour mode: the frame's raster bands */
        unsigned b, c;
        for (b = 0; b < m->b_n; ++b) {
            m->ab_line[b] = m->b_line[b];
            for (c = 0; c < 16u; ++c)
                m->ab_pal[b][c] = m->b_pal[b][c];
        }
        m->ab_n = m->b_n;
        m->ab_age = 0u;
    } else if (m->ab_n && ++m->ab_age > 8u)
        m->ab_n = 0u;
    m->b_n = 0u;
    /* a frame without a split keeps the last one: programs at 25 fps (and
       the mirror itself) do not always see a split in every frame */
    m->sp.valid = 0u;
    m->tb_done = 0u;
}

static void mirror_frame_ste(st_mirror_state_t *m)
{
    volatile uint8_t *vp = m->vpage;
    uint32_t base = ((uint32_t)vp[0x01u] << 16) | ((uint32_t)vp[0x03u] << 8) | (vp[0x0du] & 0xfeu);
    unsigned res = vp[0x60u] & 3u, i, lines, hs, split;
    int full = !m->valid || res != m->res;
    uint32_t stride, top, t0 = tnow();

    if (res == 3u)
        return;
    split = (res == 0u && m->act.valid && m->act.line < 200u) ? m->act.line : 200u;
    stride = ste_stride(vp[0x0fu], vp[0x65u], vp[0x64u], &hs);
    {   /* only lines inside ST-RAM: a read past its end is a bus error
           inside the program's VBL.  Line width and fine scroll make the STE
           picture longer than 32000 bytes; programs that split the screen
           (video counter written by a raster interrupt) set a width that
           would run off the end only below the split. */
        top = st_phystop();
        if (top < 0x80000u || top > 0x00400000u)
            top = 0x00400000u;
        if (base < 0x800u || base + 160u + 8u > top || (res && base + 32000u > top))
            return;
        lines = split;
        while (lines && base + (lines - 1u) * stride + 168u > top)
            --lines;
    }
    if (res != m->res) {
        card_clear(m);
        m->res = (uint8_t)res;
        if (m->mode8)
            col_reset(m);
    }
    m->base = base;
    if (m->mode8 && res == 0u) {                /* 256 colours, per-line palette */
        uint16_t vpal[16];
        if (full || m->c_flush)
            col_reset(m);
        for (i = 0; i < 16u; ++i)
            vpal[i] = (uint16_t)(((uint16_t)vp[0x40u + 2u * i] << 8 | vp[0x41u + 2u * i]) & 0x0fffu);
        bands_build(m, (split < 200u && !m->ab_n) ? m->act.tpal : vpal);
        if (split < 200u && !m->ab_n)           /* no bands: the split's palette below it */
            for (i = 0; i < 16u; ++i) {
                unsigned y;
                m->bmap[16u + i] = (uint8_t)col_index(m, m->act.pal[i]);
                for (y = split; y < 200u; ++y)
                    m->lband[y] = 1u;
            }
        m->t_pal += tnow() - t0;
        m->groups += nf_low8(m, 0u, lines, base, stride, hs);
        if (split < 200u) {
            uint32_t b2 = m->act.addr, st2 = ste_stride(m->act.lw, m->act.hs, m->act.hs4, &hs);
            unsigned n2 = 200u - split;
            if (b2 >= 0x800u && b2 + 168u <= top) {
                while (n2 && b2 + (n2 - 1u) * st2 + 168u > top)
                    --n2;
                m->groups += nf_low8(m, split, n2, b2, st2, hs);
            }
        }
        ++m->t_n;
        m->valid = 1u;
        return;
    }
    if (res != 0u) {                            /* medium/high: as on the ST */
        for (i = 0; i < 32u; ++i)               /* the ST path reads the real palette */
            HW8(0xFF8240u + i) = vp[0x40u + i];
        palette_sync(m, res, full);
        if (m->mode8) {
            m->groups += nf_midhigh8(m, base, res);
            m->valid = 1u;
            return;
        }
        if (res == 1u)
            m->groups += mirror_mid(m, (const uint32_t *)(uintptr_t)base, full);
        else
            m->groups += mirror_high(m, (const uint32_t *)(uintptr_t)base, full);
        m->valid = 1u;
        return;
    }
    m->t_sync += tnow() - t0;
    t0 = tnow();
    for (i = 0; i < 16u; ++i) {                 /* above a split: its own palette */
        uint16_t c = split < 200u ? m->act.tpal[i]
                   : (uint16_t)(((uint16_t)vp[0x40u + 2u * i] << 8 | vp[0x41u + 2u * i]) & 0x0fffu);
        if (!full && c == m->spal[i])
            continue;
        m->spal[i] = c;
        dac_set_ste(m, i, c);
    }
    m->t_pal += tnow() - t0;
    t0 = tnow();
    m->groups += mirror_low_ste(m, 0u, lines, base, stride, hs, full, 0);
    m->t_top += tnow() - t0;
    ++m->t_n;
    if (split < 200u) {
        uint8_t map[16];
        uint32_t b2 = m->act.addr, st2 = ste_stride(m->act.lw, m->act.hs, m->act.hs4, &hs);
        unsigned n2 = 200u - split;
        int remap = palette_map(m->act.pal, m->spal, map);
        if (b2 >= 0x800u && b2 + 168u <= top) {
            while (n2 && b2 + (n2 - 1u) * st2 + 168u > top)
                --n2;
            m->groups += mirror_low_ste(m, split, n2, b2, st2, hs, full, remap ? map : 0);
        }
    }
    m->valid = 1u;
}

/* The RAM-TOS runs games with the caches off (self-modifying code and
   depackers).  The mirror's loops are fetched from TT-RAM: without the
   instruction cache every fetch is a bus cycle and one frame took ~77 ms.
   The instruction cache is on only while the mirror runs and is cleared
   when it is switched off again, so the game never sees stale entries. */
static uint32_t icache_on(void)
{
    uint32_t old, v = 0x00000009u;              /* EI | CI */
    __asm__ __volatile__("movec %%cacr,%0\n\tmovec %1,%%cacr" : "=&d"(old) : "d"(v) : "memory");
    return old;
}

static void icache_off(uint32_t old)
{
    uint32_t v = (old & ~0x00000001u) | 0x00000008u;   /* as before, I-cache cleared */
    if (old & 1u)
        v = old | 0x00000008u;
    __asm__ __volatile__("movec %0,%%cacr" :: "d"(v) : "memory");
}

static void mirror_frame_body(void);


void mirror_frame(void)
{
    uint32_t c = icache_on();
    mirror_frame_body();
    {   /* SLV CACHE=: from now on the program runs with its caches (cleared) */
        st_mirror_state_t *m = mstate_ptr;
        /* the same validity check as mirror_frame_body: after the return to
           ATOS this memory may already be someone else's */
        if (m && m->magic == ST_MIRROR_MAGIC && m->cacr_set) {
            m->cacr_set = 0;
            c = m->game_cacr | 0x0808u;
        }
    }
    icache_off(c);
}

static void mirror_frame_st(st_mirror_state_t *m);

/* screen address + palette, as the program set them (STE: the RAM page) */
static uint32_t screen_sig(st_mirror_state_t *m)
{
    uint32_t sig;
    unsigned i;
    if (m->ste) {
        volatile uint8_t *v = m->vpage;
        sig = ((uint32_t)v[0x01u] << 16) | ((uint32_t)v[0x03u] << 8) | v[0x0du];
        for (i = 0; i < 32u; ++i)
            sig = sig * 31u + v[0x40u + i];
    } else {
        sig = ((uint32_t)SHIFTER_BASE_HI << 16) | ((uint32_t)SHIFTER_BASE_MID << 8);
        for (i = 0; i < 16u; ++i)
            sig = sig * 31u + SHIFTER_PAL[i];
    }
    return sig;
}

static void mirror_frame_body(void)
{
    st_mirror_state_t *m = mstate_ptr;
    unsigned i;

    if (!m || m->magic != ST_MIRROR_MAGIC)
        return;
    ++m->frames;
    if (m->card030) {                   /* the VBL runs: the card's watchdog waits */
        if (!m->nmi_on) {              /* first VBL: 2 frames without one -> NMI */
            CARD030_REG(CARD030_NMI_PER) = 2u;
            CARD030_REG(CARD030_NMI_KICK) = 0;   /* the counter may be left at 1 from a last trip */
            CARD030_REG(CARD030_NMI_CTL) = 1u;
            m->nmi_on = 1u;
        }
        CARD030_REG(CARD030_NMI_KICK) = 0;
    }
    if (m->ste) {
        volatile uint8_t *v = m->vpage;
        uint32_t cv = ((uint32_t)v[0x05u] << 16) | ((uint32_t)v[0x07u] << 8) | v[0x09u];
        ++m->vbl_n;
        if (cv != m->last_cnt) { m->last_cnt = cv; ++m->cflips; }
        split_frame_end(m);
        m->hw_base_prev = ((uint32_t)m->hw_hi << 16) | ((uint32_t)m->hw_mid << 8);
        ste_sync(m);
    }
    if (m->params && m->params[5]) {           /* the program runs */
        if (++m->prog_frames == 100u) {
            slv_apply(m, 1);   /* search: the mirror runs at IPL 3 */
            if (m->game_cacr)
                m->cacr_set = 1u;          /* unpacked by now: caches on (mirror_frame) */
        }
        if (m->dma_on) ++m->dma_vbls;
    }
    if (m->hold_on) {
        /* EmuTOS boots behind ATOS's "Starting ..." screen; the picture comes
           when it starts the program (flag at params+5, port/emutos bios.c)
           or after 15 s, whichever is first */
        volatile uint8_t *pp = m->params;
        int release = ++m->hold > 750u;
        if (pp[5]) {
            /* the program runs; EmuTOS's screen is still up until the program
               shows its own: wait for a new screen address or palette (or 3 s) */
            uint32_t sig = screen_sig(m);
            if (!m->hold_started) { m->hold_started = 1u; m->hold_sig = sig; m->hold_after = 0; }
            else if (sig != m->hold_sig || ++m->hold_after > 150u)
                release = 1;
        }
        if (release) {
            m->hold_on = 0u;
            m->valid = 0u;
            m->res = 0xffu;     /* clear the card, then the whole picture */
            for (i = 0; i < 16u; ++i)
                m->spal[i] = 0xffffu, m->pal[i] = 0xffffu;
        } else {
            if (!m->hold_drawn) {
                char t[40];
                const volatile char *path = (const volatile char *)(pp + 0x80);
                unsigned n = 0, k = 0, s0 = 0, s1 = 0, j;
                while (path[n] && n < 119u) ++n;
                for (j = 0; j < n; ++j)          /* last two backslashes */
                    if (path[j] == 0x5c) { s0 = s1; s1 = j + 1u; }
                /* folder name ("STARDUST"), or the file name for a root program */
                {
                    unsigned a = s0, b = s1 ? s1 - 1u : n;
                    if (!s0 || b <= a) { a = s1; b = n; }
                    for (j = 0; "Starting "[j]; ++j) t[k++] = "Starting "[j];
                    for (j = a; j < b && k < 34u; ++j) t[k++] = path[j];
                    t[k++] = '.'; t[k++] = '.'; t[k++] = '.'; t[k] = 0;
                }
                card_clear(m);
                dac_set(m, 0u, 0u, 0u, 1u);
                dac_set(m, 1u, 7u, 7u, 7u);
                dialog_text(m, 232u, t);
                m->hold_drawn = 1u;
            }
            return;
        }
    }
    if (m->busy || ++m->phase < m->every)
        return;                 /* nested into a frame being drawn: sync only */
    m->phase = 0;
    ++m->mirrored;
    m->busy = 1u;
    /* VBLs may come in while drawing (IPL 3): the program's VBL keeps 50 Hz */
    __asm__ __volatile__("move.w #0x2300,%%sr" ::: "memory");
    {
        uint32_t t0 = hz200(), f0 = tnow(), cost;
        if (m->ste) {
            if (!m->hz_first) m->hz_first = t0;
            mirror_frame_ste(m);
            m->cost_ticks += hz200() - t0;
        } else
            mirror_frame_st(m);
        cost = tnow() - f0;
        if (m->ste) m->t_low += cost;
        /* Pace: the mirror may take ~30 % of the time between two mirrored
           frames; above that it draws less often (up to every_max), well
           below it (6 %) more often again (down to every_min).  Measured
           over 16 mirrored frames; no division (no libgcc in the blob). */
        m->cost_acc += cost;
        if (++m->cost_n >= 16u) {
            uint32_t budget = ((uint32_t)m->every << 13) + ((uint32_t)m->every << 12);   /* 16 x every x 768 */
            if (m->cost_acc > (budget >> 2) + (budget >> 4)) {
                m->every_pad = 0;
                if (m->every < m->every_max) { ++m->every; ++m->every_up; }
            } else if (m->cost_acc < (budget >> 4)) {
                /* 6 %, four windows in a row: one step faster must stay
                   well under 30 %, and a few cheap frames are no trend */
                if (++m->every_pad >= 4u && m->every > m->every_min) {
                    --m->every; ++m->every_down; m->every_pad = 0;
                }
            } else
                m->every_pad = 0;
            m->cost_acc = 0; m->cost_n = 0;
        }
    }
    __asm__ __volatile__("move.w #0x2700,%%sr" ::: "memory");
    m->busy = 0u;
}

static void mirror_frame_st(st_mirror_state_t *m)
{
    uint32_t base;
    unsigned res;
    int full;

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
    if (res == 0u && m->nf_mir)
        m->groups += nf_mirror(m, 0u, 200u, base, 160u, 0u, 0);
    else if (res == 0u)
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
    if (m && m->magic == ST_MIRROR_MAGIC && m->quit_req && !m->busy)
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

static void kb_byte(st_mirror_state_t *m, uint8_t b, int nmi);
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
    kb_byte(m, b, 0);
}

/* ATOS030 card NMI (st_mirror_entry.S): the VBL is not running.  A byte the
   ACIA has held since the previous NMI (two frames) is one nobody reads -
   the program polls nothing - so taking it steals nothing; a byte seen for
   the first time is left for a program that polls with interrupts masked.
   With the one-byte ACIA the ESC make is often overwritten by its break
   (0x81), so in this path the break counts as ESC too. */
/* Leaving the program (resume or reboot): the card's watchdog off before
   anything else.  The resume entry copies ST-RAM back for a while with every
   interrupt masked and then puts the kernel's VBR in, whose level-7 vector
   is the BIOS's "unexpected exception": an NMI from the still-running
   watchdog there nested in the BIOS's own error screen for ever (Techno
   Ballroom ended, ATOS never came back). */
void mirror_nmi_off(void)
{
    st_mirror_state_t *m = mstate_ptr;
    if (!m || m->magic != ST_MIRROR_MAGIC || !m->card030)
        return;
    CARD030_REG(CARD030_NMI_CTL) = 0;
    (void)CARD030_REG(CARD030_NMI_ACK);
}

void mirror_nmi(void)
{
    st_mirror_state_t *m = mstate_ptr;
    if (!m || m->magic != ST_MIRROR_MAGIC)
        return;
    (void)CARD030_REG(CARD030_NMI_ACK);
    ++m->nmi_n;
    if (m->nmi_busy)                    /* the exit question is up: the card keeps firing */
        return;
    m->nmi_busy = 1u;
    if (ACIA_CTRL & 1u) {
        if (m->nmi_rx) {
            m->nmi_rx = 0;
            ++m->nmi_keys;
            kb_byte(m, ACIA_DATA, 1);
        } else
            m->nmi_rx = 1;
    } else
        m->nmi_rx = 0;
    if (m->quit_req && !m->busy && !m->dlg_on)
        mirror_dialog(m);                   /* switches the watchdog off and on itself */
    m->nmi_busy = 0;
}

static void kb_byte(st_mirror_state_t *m, uint8_t b, int nmi)
{
    ++m->kb_bytes;
    /* diagnostics for a debugger: count and last bytes at params+0x70 */
    {
        volatile uint8_t *d = m->params + 0x70u;
        *(volatile uint32_t *)(void *)d = m->kb_bytes;
        d[4 + (m->kb_bytes & 7u)] = b;
    }
    if (m->kb_skip) { --m->kb_skip; return; }
    if (b >= 0xf6u) { m->kb_skip = (uint8_t)ikbd_follow(b); return; }
    {   /* ESC break counts as the press when its make was not seen: in the
           NMI path the one-byte ACIA overwrote it, in the ACIA path the make
           was left because the break was already waiting (a late keyboard
           interrupt) - before this, one ESC of the pair could get lost and
           ESC ESC did not open the exit question now and then */
        uint8_t prev = m->nmi_last;
        m->nmi_last = b;
        if (b == 0x81u) {
            if (prev == 0x01u) return;          /* the make was seen: one press */
            b = 0x01u;
        }
    }
    (void)nmi;
    if (b == 0x01u) {                           /* ESC: twice within 0.7 s */
        if (m->esc_seen && m->frames - m->esc_frame <= 35u) {
            m->quit_req = 1u;
            m->esc_seen = 0u;
        } else {
            m->esc_seen = 1u;
            m->esc_frame = m->frames;
        }
    } else if (b < 0x80u && b != 0x38u)
        m->esc_seen = 0u;                       /* another key between them */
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
    if (m->mode8) {                     /* 640x480x8: one byte per pixel */
        for (i = 0; i < n; ++i) {
            const uint8_t *g = emutos_font8[(uint8_t)t[i]];
            for (r = 0; r < 16u; ++r) {
                volatile uint8_t *c = m->card + (y + r) * ST_MIRROR_PITCH8 + (gx + 2u * i) * 8u;
                unsigned b, bits = g[r >> 1];
                for (b = 0; b < 8u; ++b, c += 2) {
                    uint8_t v = (bits & (0x80u >> b)) ? 1u : 0u;
                    c[0] = v; c[1] = v;
                }
            }
        }
        return;
    }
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
extern void mirror_resume(void) __attribute__((noreturn));

static void mirror_dialog(st_mirror_state_t *m)
{
    uint16_t sr;
    uint8_t vol[3], skip = 0, b;
    unsigned i;
    int done = 0;

    __asm__ __volatile__("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) :: "memory");
    if (m->dlg_on) {                    /* already asked (an NMI inside the question) */
        __asm__ __volatile__("move.w %0,%%sr" :: "d"(sr) : "memory");
        return;
    }
    m->dlg_on = 1u;
    /* The question waits with every interrupt masked: the VBL stops kicking
       the card's watchdog, whose NMI would open a second question inside this
       one (two questions, keys eaten).  The NMI path did this itself; the VBL
       path (mirror_post_frame) did not. */
    if (m->card030)
        CARD030_REG(CARD030_NMI_CTL) = 0;
    ++m->kb_dialogs;
    for (i = 0; i < 3u; ++i) {          /* mute the YM, keep its volumes */
        YM_SEL = (uint8_t)(8u + i); vol[i] = YM_SEL;
        YM_DATA = 0;
    }
    card_clear(m);
    dac_set(m, 0u, 0u, 0u, 0u);
    dac_set(m, 1u, 7u, 7u, 7u);
    dialog_text(m, 212u, "EXIT TO ATOS?");
    dialog_text(m, 252u, "Y / N");

    while (!done) {
        if (!(ACIA_CTRL & 1u))
            continue;
        b = ACIA_DATA;
        if (skip) { --skip; continue; }
        if (b >= 0xf6u) { skip = (uint8_t)ikbd_follow(b); continue; }
        if (b == 0x15u || b == 0x2cu)           /* Y (or Z on a QWERTZ map) */
            mirror_resume();                    /* reboots if there is no snapshot */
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
    if (m->card030 && m->nmi_on) {      /* watchdog back, counting from the start */
        CARD030_REG(CARD030_NMI_KICK) = 0;
        CARD030_REG(CARD030_NMI_CTL) = 1u;
    }
    m->dlg_on = 0;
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

/* SLV patches: every place in ST-RAM (word aligned, from 0x800 to phystop)
   where a pattern occurs gets its replacement.  Runs once, with the program
   unpacked; the instruction cache is flushed afterwards. */
static void slv_apply(st_mirror_state_t *m, int scan)
{
    uint32_t top = m->params ? ((volatile uint32_t *)(void *)m->params)[6] : 0x400000u, a, k, n;
    unsigned i;
    if (m->slv_done || !m->slv_n) return;
    if (scan) m->slv_done = 1u;
    if (top > 0x00e00000u || top < 0x10000u) top = 0x400000u;
    for (i = 0; i < m->slv_n; ++i) {
        const uint8_t *f = m->slv_find[i], *r = m->slv_rep[i];
        uint16_t w0 = (uint16_t)((f[0] << 8) | f[1]);
        n = m->slv_len[i];
        if (n < 2u) continue;
        if (m->slv_mask & (1u << i)) continue;     /* done */
        if (m->slv_at[i] >= 0x800u && m->slv_at[i] < top &&
            n <= top - m->slv_at[i]) {          /* known place: no search (an @ from the file: no wrap) */
            volatile uint8_t *p = (volatile uint8_t *)(uintptr_t)m->slv_at[i];
            for (k = 0; k < n && p[k] == f[k]; ++k) ;
            if (k == n) {
                for (k = 0; k < n; ++k) p[k] = r[k];
                ++m->slv_hits;
                m->slv_mask |= (uint8_t)(1u << i);
                continue;
            }
            m->slv_at[i] = 0;                      /* moved: search */
        }
        if (!scan || (m->slv_mask & (1u << i))) continue;
        m->slv_mask |= (uint8_t)(1u << i);
        /* one long read covers two candidate words: half the bus cycles */
        for (a = 0x800u; a + 4u + n <= top; a += 4u) {
            uint32_t l = *(volatile uint32_t *)(uintptr_t)a, off;
            for (off = 0; off < 4u; off += 2u) {
                volatile uint8_t *p = (volatile uint8_t *)(uintptr_t)(a + off);
                if ((uint16_t)(off ? l : l >> 16) != w0) continue;
                for (k = 2u; k < n && p[k] == f[k]; ++k) ;
                if (k < n) continue;
                for (k = 0; k < n; ++k) p[k] = r[k];
                ++m->slv_hits;
                if (!m->slv_at[i]) m->slv_at[i] = a + off;
            }
        }
    }
    __asm__ __volatile__("movec %%cacr,%%d0\n\tor.w #0x0808,%%d0\n\tmovec %%d0,%%cacr" ::: "d0", "memory");
}

static void pflusha(void)
{
    __asm__ __volatile__(".long 0xf0002400" ::: "memory");    /* pflusha (68030) */
}
/* A data access to a trapped STE page (see st_mirror_state_t.lc): give the
   register its side effect, map the shadow page and rerun the access with
   the trace bit set; mirror_trace() takes the page away again. */
static int mirror_trap(st_mirror_state_t *m, unsigned idx, uint32_t addr, uint16_t ssw, uint16_t *frame)
{
    unsigned r = addr & 0xffu;
    int rd = (ssw & 0x0040u) != 0;
    if (idx == 0u) {
        if (rd && r >= 0x05u && r <= 0x09u) {      /* video counter: the real one, now */
            m->vpage[0x05u] = HW8(0xFF8205u);
            m->vpage[0x07u] = HW8(0xFF8207u);
            m->vpage[0x09u] = HW8(0xFF8209u);
        }
    } else if (r > STE_DMA_LAST) {
        m->dma_bad_addr = addr; m->dma_bad_ssw = ssw; ++m->dma_bad_n;
        m->dma_bad_pc = ((uint32_t)frame[1] << 16) | frame[2];
        return 0;                                  /* no STE register: the program's bus error */
    } else if (rd && r >= 0x22u && r <= 0x25u) {
        mirror_mw_step(m);                         /* microwire: shift on */
        ++m->mw_reads;
    }
    else if (!rd && (r == 0x22u || r == 0x23u) && (m->dpage[0x22u] || m->dpage[0x23u])) {
        /* a new command over one nobody waited for: finish the old one */
        if (!m->mw_busy) mirror_mw_step(m);
        mirror_mw_step(m);
    }
    ++m->trap_n[idx];
    if (!m->slv_done && m->slv_n && m->params && m->params[5])
        slv_apply(m, 0);       /* known places only: a search here (IPL of the program, often
                                  7) would starve the keyboard ACIA for seconds */
    m->lc[m->lc_slot[idx]] = m->lc_valid[idx];
    pflusha();
    frame[0] |= 0x8000u;                           /* T1: trace after this instruction */
    m->trap_pend = (uint8_t)(idx + 1u);
    m->trap_reg = (uint8_t)r;
    return 1;                                      /* DF stays set: the cycle is rerun */
}
int mirror_trace(uint16_t *frame)
{
    st_mirror_state_t *m = mstate_ptr;
    if (!m || m->magic != ST_MIRROR_MAGIC || !m->trap_pend)
        return 0;
    m->lc[m->lc_slot[m->trap_pend - 1u]] = 0u;     /* invalid again */
    pflusha();
    if (m->trap_pend == 2u) {                      /* DMA page: void bytes read 0xFF again */
        unsigned r, e = m->trap_reg + 8u;          /* an access touches at most 8 bytes (MOVEP.L) */
        for (r = m->trap_reg; r < e && r <= STE_DMA_LAST; ++r)
            if (ste_dma_void(r)) m->dpage[r] = 0xffu;
    }
    m->trap_pend = 0;
    frame[0] &= (uint16_t)~0xc000u;
    return 1;
}

/* Compatibility log: one entry per distinct (address, PC).  The trapped
   STE pages fault on purpose and are counted separately (dma_rd/dma_wr). */
static void be_log(st_mirror_state_t *m, uint32_t addr, uint32_t pc, uint16_t ssw)
{
    unsigned i;
    uint32_t pg = addr & 0x00ffff00u;
    if (m->trap_on && (pg == STE_PAGE_VIDEO || pg == STE_PAGE_DMA))
        return;
    if (m->log_magic != ST_LOG_MAGIC) {
        for (i = 0; i < ST_LOG_BE; ++i) m->be_log[i].n = 0;
        m->log_be_lost = 0;
        m->log_magic = ST_LOG_MAGIC;
    }
    for (i = 0; i < ST_LOG_BE; ++i) {
        st_be_log_t *e = &m->be_log[i];
        if (e->n && e->addr == addr && e->pc == pc) {
            if (e->n != 0xffffu) ++e->n;
            return;
        }
        if (!e->n) {
            e->addr = addr; e->pc = pc; e->ssw = ssw; e->n = 1u;
            return;
        }
    }
    ++m->log_be_lost;
}

/* Header values for the loader (st_mirror_entry.S +56/+60): absolute
   symbols from the C side, so the size always matches this build. */
void mirror_hdr_values(void);
void mirror_hdr_values(void)
{
    __asm__ __volatile__(".globl mirror_abi\n\t.set mirror_abi, %c0\n\t"
                         ".globl mirror_state_bytes\n\t.set mirror_state_bytes, %c1"
                         :: "i"(ST_MIRROR_ABI), "i"(sizeof(st_mirror_state_t)));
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
    be_log(m, addr, pc, ssw);
    if (m->user_prot && !(ssw & 0x0004u)) {
        /* user mode (FC 1/2): the user tree's protected pages - the program
           gets the bus error an ST gives it (never an STE register trap) */
        ++m->user_be_n; m->user_be_addr = addr; m->user_be_pc = pc;
        return 0;
    }
    if (m->trap_on && m->trap_pend && (ssw & 0x0100u) &&
        ((addr & 0x00ffff00u) == STE_PAGE_DMA || (addr & 0x00ffff00u) == STE_PAGE_VIDEO) &&
        m->lc[m->lc_slot[m->trap_pend - 1u]] == 0u) {
        /* A trap is "pending" but its page is unmapped again: the trace after
           the trapped instruction never came (the instruction raised another
           exception, or its handler left without RTE).  Start over instead of
           sending every later access to the program as a bus error. */
        m->trap_pend = 0;
        ++m->trap_lost; m->trap_lost_pc = pc;
    }
    if (m->trap_on && (ssw & 0x0100u) && !m->trap_pend && m->lc[m->lc_slot[(addr & 0x00ffff00u) == STE_PAGE_DMA ? 1u : 0u]] == 0u) {
        uint32_t pg = addr & 0x00ffff00u;
        if (pg == STE_PAGE_VIDEO) return mirror_trap(m, 0u, addr, ssw, frame);
        if (pg == STE_PAGE_DMA) {
            uint16_t *c = (ssw & 0x0040u) ? &m->dma_rd[addr & 0xffu] : &m->dma_wr[addr & 0xffu];
            if (*c != 0xffffu) ++*c;
            return mirror_trap(m, 1u, addr, ssw, frame);
        }
    }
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
