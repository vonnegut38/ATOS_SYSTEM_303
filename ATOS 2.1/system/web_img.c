/* web_img.c - GIF / PNG / JPEG decoding for WebATOS (31.12.2026, stage C).
 * See web_img.h.  Written for this project; no outside code. */
#include "web.h"
#include "web_img.h"

/* --- palette and dithering -------------------------------------------------------- */
static uint16_t pal[256]; static unsigned npal;
static uint8_t lut[4096];          /* 12-bit RGB -> palette index, 0xff = not yet known */
void wimg_palette(const uint16_t *p, unsigned count)
{
    unsigned i;
    if (count > 255u) count = 255u;
    for (i = 0; i < count; ++i) pal[i] = p[i];
    npal = count;
    for (i = 0; i < 4096u; ++i) lut[i] = 0xff;
}
static uint8_t nearest(unsigned k)
{
    int r = (int)(k >> 8), g = (int)(k >> 4 & 15), b = (int)(k & 15);
    uint32_t best = 0xffffffffu; unsigned i, bi = 0;
    for (i = 0; i < npal; ++i) {
        int dr = r - (pal[i] >> 8 & 15), dg = g - (pal[i] >> 4 & 15), db = b - (pal[i] & 15);
        uint32_t d = (uint32_t)(dr * dr * 3 + dg * dg * 4 + db * db * 2);
        if (d < best) { best = d; bi = i; if (!d) break; }
    }
    lut[k] = (uint8_t)bi;
    return (uint8_t)bi;
}
static const int8_t bayer[16] = {-8, 0, -6, 2, 4, -4, 6, -2, -5, 3, -7, 1, 7, -1, 5, -3};

/* --- the sink: scale + dither ------------------------------------------------------- */
static struct { int sw, sh, dw, dh; uint8_t *out; uint8_t bg; uint16_t *xmap; } sk;
#ifdef WIMG_HOST_TEST
uint8_t *wimg_test_rgb;            /* host test: the scaled rows before dithering */
#endif
static void sink_row(int sy, const uint8_t *rgba)
{
    int d;
    if (sy < 0 || sy >= sk.sh) return;
#ifdef WIMG_HOST_TEST
    if (wimg_test_rgb) {
        for (d = (int)(((int32_t)sy * sk.dh + sk.sh - 1) / sk.sh); d < sk.dh && (int32_t)d * sk.sh / sk.dh == sy; ++d) {
            int x; for (x = 0; x < sk.dw; ++x) { const uint8_t *q = rgba + (uint32_t)sk.xmap[x] * 4u; uint8_t *o = wimg_test_rgb + ((uint32_t)d * (uint32_t)sk.dw + (uint32_t)x) * 4u;
                o[0] = q[0]; o[1] = q[1]; o[2] = q[2]; o[3] = q[3]; } }
    }
#endif
    d = (int)(((int32_t)sy * sk.dh + sk.sh - 1) / sk.sh);
    for (; d < sk.dh && (int32_t)d * sk.sh / sk.dh == sy; ++d) {
        uint8_t *o = sk.out + (uint32_t)d * (uint32_t)sk.dw;
        const int8_t *bt = bayer + ((d & 3) << 2);
        int x;
        for (x = 0; x < sk.dw; ++x) {
            const uint8_t *p = rgba + (uint32_t)sk.xmap[x] * 4u;
            int t = bt[x & 3], r, g, b; unsigned k;
            if (p[3] < 128) { o[x] = sk.bg; continue; }
            r = p[0] + t; g = p[1] + t; b = p[2] + t;
            r = r < 0 ? 0 : r > 255 ? 255 : r;
            g = g < 0 ? 0 : g > 255 ? 255 : g;
            b = b < 0 ? 0 : b > 255 ? 255 : b;
            k = (unsigned)(r >> 4) << 8 | (unsigned)(g >> 4) << 4 | (unsigned)(b >> 4);
            o[x] = lut[k] != 0xff ? lut[k] : nearest(k);
        }
    }
}

/* scratch memory */
static uint8_t *sc; static uint32_t sc_left;
static void *salloc(uint32_t n)
{
    void *p;
    n = (n + 3u) & ~3u;
    if (n > sc_left) return 0;
    p = sc; sc += n; sc_left -= n;
    return p;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static unsigned le16(const uint8_t *p) { return (unsigned)p[0] | (unsigned)p[1] << 8; }
static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }

/* --- probe ----------------------------------------------------------------------------- */
static int gif_frame(const uint8_t *d, uint32_t n, uint32_t *pos)
{
    uint32_t p = 13;
    if (d[10] & 0x80) p += 3u * (2u << (d[10] & 7));
    while (p < n) {
        uint8_t b = d[p++];
        if (b == 0x2c) { *pos = p; return p + 9u <= n; }
        if (b == 0x21) { ++p; while (p < n && d[p]) p += d[p] + 1u; ++p; continue; }
        return 0;
    }
    return 0;
}
int wimg_probe(const uint8_t *d, uint32_t n, int *w, int *h)
{
    *w = *h = 0;
    if (n >= 13u && d[0] == 'G' && d[1] == 'I' && d[2] == 'F') {
        uint32_t p;
        if (!gif_frame(d, n, &p)) return 0;
        *w = (int)le16(d + p + 4); *h = (int)le16(d + p + 6);
        return *w && *h ? WIMG_GIF : 0;
    }
    if (n >= 33u && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') {
        *w = (int)be32(d + 16); *h = (int)be32(d + 20);
        if (d[28]) return WIMG_OTHER;                 /* interlaced: not yet */
        return *w > 0 && *h > 0 && *w < 16384 && *h < 16384 ? WIMG_PNG : 0;
    }
    if (n >= 4u && d[0] == 0xff && d[1] == 0xd8) {
        uint32_t p = 2;
        while (p + 9u < n) {
            unsigned m, len;
            if (d[p] != 0xff) { ++p; continue; }
            m = d[p + 1];
            if (m == 0xff) { ++p; continue; }
            if (m == 0xd8 || (m >= 0xd0 && m <= 0xd7) || m == 0x01) { p += 2; continue; }
            len = be16(d + p + 2);
            if (m == 0xc0 || m == 0xc1) { *h = (int)be16(d + p + 5); *w = (int)be16(d + p + 7); return *w && *h ? WIMG_JPEG : 0; }
            if (m == 0xc2 || (m >= 0xc3 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc)) {
                *h = (int)be16(d + p + 5); *w = (int)be16(d + p + 7); return WIMG_OTHER; }
            p += 2u + len;
        }
        return 0;
    }
    return 0;
}

/* --- GIF ------------------------------------------------------------------------------------ */
static int gif_decode(const uint8_t *d, uint32_t n)
{
    uint32_t p;
    const uint8_t *ct; unsigned ncol; int trans = -1;
    unsigned w, h, flags, interlace, mcs;
    uint16_t *prefix; uint8_t *suffix, *stack, *row, *rgba;
    /* graphic control extension before the frame: transparency */
    {   uint32_t q = 13;
        if (d[10] & 0x80) q += 3u * (2u << (d[10] & 7));
        while (q < n && d[q] == 0x21) {
            if (q + 7u < n && d[q + 1] == 0xf9 && d[q + 2] == 4 && (d[q + 3] & 1)) trans = d[q + 6];
            q += 2; while (q < n && d[q]) q += d[q] + 1u; ++q;
        }
    }
    if (!gif_frame(d, n, &p)) return 0;
    w = le16(d + p + 4); h = le16(d + p + 6); flags = d[p + 8]; p += 9;
    interlace = flags & 0x40;
    if (flags & 0x80) { ct = d + p; ncol = 2u << (flags & 7); p += 3u * ncol; }
    else if (d[10] & 0x80) { ct = d + 13; ncol = 2u << (d[10] & 7); }
    else return 0;
    if (p >= n) return 0;
    mcs = d[p++];
    if (mcs < 2u || mcs > 8u) return 0;
    prefix = (uint16_t *)salloc(4096u * 2u); suffix = (uint8_t *)salloc(4096u); stack = (uint8_t *)salloc(4097u);
    row = (uint8_t *)salloc(w); rgba = (uint8_t *)salloc(w * 4u);
    if (!prefix || !suffix || !stack || !row || !rgba) return 0;
    {
        unsigned clear = 1u << mcs, eoi = clear + 1u, next = clear + 2u, size = mcs + 1u, k;
        int old = -1; unsigned first = 0;
        uint32_t bits = 0; unsigned nbits = 0, blk = 0;
        unsigned x = 0, y = 0, pass = 0;
        static const uint8_t pstart[4] = {0, 4, 2, 1}, pstep[4] = {8, 8, 4, 2};
        for (k = 0; k < clear; ++k) { prefix[k] = 0xffff; suffix[k] = (uint8_t)k; }
        for (;;) {
            unsigned code, in, sp = 0;
            while (nbits < size) {
                if (!blk) { if (p >= n) goto done; blk = d[p++]; if (!blk) goto done; }
                if (p >= n) goto done;
                bits |= (uint32_t)d[p++] << nbits; nbits += 8; --blk;
            }
            code = bits & ((1u << size) - 1u); bits >>= size; nbits -= size;
            if (code == clear) { next = clear + 2u; size = mcs + 1u; old = -1; continue; }
            if (code == eoi) break;
            in = code;
            if (old < 0) { stack[sp++] = suffix[code < clear ? code : 0]; first = code < clear ? code : 0; old = (int)code; }
            else {
                if (code >= next) { stack[sp++] = (uint8_t)first; code = (unsigned)old; }
                while (code >= clear && sp < 4096u) { stack[sp++] = suffix[code]; code = prefix[code]; if (code == 0xffff) break; }
                first = code & 0xffu;
                stack[sp++] = (uint8_t)first;
                if (next < 4096u) { prefix[next] = (uint16_t)old; suffix[next] = (uint8_t)first; ++next;
                    if (next == (1u << size) && size < 12u) ++size; }
                old = (int)in;
            }
            while (sp) {
                row[x++] = stack[--sp];
                if (x == w) {
                    unsigned i;
                    for (i = 0; i < w; ++i) {
                        unsigned c = row[i];
                        uint8_t *o = rgba + i * 4u;
                        if (c >= ncol) c = 0;
                        o[0] = ct[c * 3u]; o[1] = ct[c * 3u + 1u]; o[2] = ct[c * 3u + 2u]; o[3] = (int)c == trans ? 0 : 255;
                    }
                    sink_row((int)y, rgba);
                    x = 0;
                    if (interlace) {
                        y += pstep[pass];
                        while (y >= h && pass < 3u) { ++pass; y = pstart[pass]; }
                        if (y >= h) goto done;
                    } else if (++y >= h) goto done;
                }
            }
        }
    }
done:
    return 1;
}

/* --- inflate (zlib stream spread over the PNG's IDAT chunks) ------------------------------- */
static struct {
    const uint8_t *d; uint32_t n, p, left;     /* p: next byte, left: bytes left in this IDAT */
    uint32_t bits; unsigned nbits;
    uint8_t *win; uint32_t wpos;
    int err;
} zs;
static int z_byte(void)
{
    while (!zs.left) {
        /* next IDAT: skip CRC, then chunk headers until IDAT */
        zs.p += 4;
        for (;;) {
            uint32_t len;
            if (zs.p + 8u > zs.n) { zs.err = 1; return 0; }
            len = be32(zs.d + zs.p);
            if (zs.d[zs.p + 4] == 'I' && zs.d[zs.p + 5] == 'D' && zs.d[zs.p + 6] == 'A' && zs.d[zs.p + 7] == 'T') {
                zs.p += 8; zs.left = len; break; }
            zs.p += 12u + len;
        }
    }
    if (zs.p >= zs.n) { zs.err = 1; return 0; }
    --zs.left;
    return zs.d[zs.p++];
}
static unsigned z_bits(unsigned k)
{
    unsigned v;
    while (zs.nbits < k) { zs.bits |= (uint32_t)z_byte() << zs.nbits; zs.nbits += 8; if (zs.err) return 0; }
    v = zs.bits & ((1u << k) - 1u);
    zs.bits >>= k; zs.nbits -= k;
    return v;
}
typedef struct { uint16_t count[16]; uint16_t sym[288]; } huff_t;
static void huff_build(huff_t *h, const uint8_t *len, unsigned n)
{
    uint16_t off[16]; unsigned i;
    for (i = 0; i < 16u; ++i) h->count[i] = 0;
    for (i = 0; i < n; ++i) h->count[len[i]]++;
    h->count[0] = 0;
    off[1] = 0;
    for (i = 1; i < 15u; ++i) off[i + 1] = (uint16_t)(off[i] + h->count[i]);
    for (i = 0; i < n; ++i) if (len[i]) h->sym[off[len[i]]++] = (uint16_t)i;
}
static int huff_dec(const huff_t *h)
{
    int code = 0, first = 0, index = 0; unsigned l;
    for (l = 1; l < 16u; ++l) {
        int count;
        code |= (int)z_bits(1);
        count = h->count[l];
        if (code - count < first) return h->sym[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
        if (zs.err) return -1;
    }
    return -1;
}
/* PNG rows */
static struct { uint8_t *cur, *prev, *rgba; uint32_t stride, at; int y, h, w, bpp, ctype, depth; const uint8_t *plte; unsigned nplte;
                uint8_t trns[256]; int trns_gray, trns_r, trns_g, trns_b; } pr;
static void png_row_done(void)
{
    uint32_t i, s = pr.stride;
    uint8_t *c = pr.cur + 1, *p = pr.prev + 1;
    int bpp = pr.bpp, x;
    switch (pr.cur[0]) {
    case 1: for (i = (uint32_t)bpp; i < s; ++i) c[i] = (uint8_t)(c[i] + c[i - bpp]); break;
    case 2: for (i = 0; i < s; ++i) c[i] = (uint8_t)(c[i] + p[i]); break;
    case 3: for (i = 0; i < s; ++i) c[i] = (uint8_t)(c[i] + ((i >= (uint32_t)bpp ? c[i - bpp] : 0) + p[i]) / 2); break;
    case 4: for (i = 0; i < s; ++i) {
            int a = i >= (uint32_t)bpp ? c[i - bpp] : 0, b = p[i], cc = i >= (uint32_t)bpp ? p[i - bpp] : 0;
            int pp = a + b - cc, pa = pp > a ? pp - a : a - pp, pb = pp > b ? pp - b : b - pp, pc = pp > cc ? pp - cc : cc - pp;
            c[i] = (uint8_t)(c[i] + (pa <= pb && pa <= pc ? a : pb <= pc ? b : cc)); }
        break;
    default: break;
    }
    /* to RGBA */
    for (x = 0; x < pr.w; ++x) {
        uint8_t *o = pr.rgba + (uint32_t)x * 4u; unsigned v, r, g, b, a = 255;
        if (pr.depth < 8) {
            unsigned per = 8u / (unsigned)pr.depth, sh = 8u - (unsigned)pr.depth * ((unsigned)x % per + 1u);
            v = (c[(unsigned)x / per] >> sh) & ((1u << pr.depth) - 1u);
            if (pr.ctype == 3) { if (v >= pr.nplte) v = 0; r = pr.plte[v * 3u]; g = pr.plte[v * 3u + 1u]; b = pr.plte[v * 3u + 2u]; a = pr.trns[v]; }
            else { r = g = b = v * 255u / ((1u << pr.depth) - 1u); if ((int)v == pr.trns_gray) a = 0; }
        } else {
            unsigned step = (unsigned)pr.depth / 8u;   /* 1 or 2: take the high byte */
            const uint8_t *q = c + (uint32_t)x * (uint32_t)bpp;
            switch (pr.ctype) {
            case 0: r = g = b = q[0]; if (step == 1u && (int)q[0] == pr.trns_gray) a = 0; break;
            case 2: r = q[0]; g = q[step]; b = q[2u * step];
                if (step == 1u && (int)r == pr.trns_r && (int)g == pr.trns_g && (int)b == pr.trns_b) a = 0;
                break;
            case 3: v = q[0]; if (v >= pr.nplte) v = 0; r = pr.plte[v * 3u]; g = pr.plte[v * 3u + 1u]; b = pr.plte[v * 3u + 2u]; a = pr.trns[v]; break;
            case 4: r = g = b = q[0]; a = q[step]; break;
            default: r = q[0]; g = q[step]; b = q[2u * step]; a = q[3u * step]; break;
            }
        }
        o[0] = (uint8_t)r; o[1] = (uint8_t)g; o[2] = (uint8_t)b; o[3] = (uint8_t)a;
    }
    sink_row(pr.y, pr.rgba);
    ++pr.y;
    { uint8_t *t = pr.prev; pr.prev = pr.cur; pr.cur = t; }
    pr.at = 0;
}
static void out_byte(uint8_t b)
{
    zs.win[zs.wpos++ & 32767u] = b;
    if (pr.y >= pr.h) return;
    pr.cur[pr.at++] = b;
    if (pr.at == pr.stride + 1u) png_row_done();
}
static int inflate_all(huff_t *lit, huff_t *dist)
{
    static const uint16_t lbase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const uint8_t lext[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const uint16_t dbase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const uint8_t dext[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    int last;
    (void)z_byte(); (void)z_byte();             /* zlib header */
    do {
        unsigned type;
        last = (int)z_bits(1);
        type = z_bits(2);
        if (zs.err) return 0;
        if (type == 0) {
            unsigned len, k;
            zs.bits = 0; zs.nbits = 0;
            len = (unsigned)z_byte(); len |= (unsigned)z_byte() << 8; (void)z_byte(); (void)z_byte();
            for (k = 0; k < len && !zs.err; ++k) out_byte((uint8_t)z_byte());
        } else if (type == 1 || type == 2) {
            uint8_t lens[320];
            unsigned nlen, ndist, i;
            if (type == 1) {
                for (i = 0; i < 144u; ++i) lens[i] = 8;
                for (; i < 256u; ++i) lens[i] = 9;
                for (; i < 280u; ++i) lens[i] = 7;
                for (; i < 288u; ++i) lens[i] = 8;
                huff_build(lit, lens, 288);
                for (i = 0; i < 30u; ++i) lens[i] = 5;
                huff_build(dist, lens, 30);
            } else {
                static const uint8_t ord[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
                unsigned ncode; huff_t *cl = dist;
                nlen = z_bits(5) + 257u; ndist = z_bits(5) + 1u; ncode = z_bits(4) + 4u;
                for (i = 0; i < 19u; ++i) lens[i] = 0;
                for (i = 0; i < ncode; ++i) lens[ord[i]] = (uint8_t)z_bits(3);
                huff_build(cl, lens, 19);
                for (i = 0; i < nlen + ndist;) {
                    int s = huff_dec(cl); unsigned rep = 0; uint8_t val = 0;
                    if (s < 0) return 0;
                    if (s < 16) { lens[i++] = (uint8_t)s; continue; }
                    if (s == 16) { if (!i) return 0; val = lens[i - 1u]; rep = 3u + z_bits(2); }
                    else if (s == 17) rep = 3u + z_bits(3);
                    else rep = 11u + z_bits(7);
                    while (rep-- && i < nlen + ndist) lens[i++] = val;
                }
                huff_build(lit, lens, nlen);
                huff_build(dist, lens + nlen, ndist);
            }
            for (;;) {
                int s = huff_dec(lit);
                if (s < 0) return 0;
                if (s < 256) { out_byte((uint8_t)s); continue; }
                if (s == 256) break;
                s -= 257;
                if (s >= 29) return 0;
                {   unsigned len = lbase[s] + z_bits(lext[s]); int ds = huff_dec(dist); uint32_t dd;
                    if (ds < 0 || ds >= 30) return 0;
                    dd = dbase[ds] + z_bits(dext[ds]);
                    while (len--) out_byte(zs.win[(zs.wpos - dd) & 32767u]);
                }
                if (zs.err || pr.y >= pr.h) break;
            }
        } else return 0;
        if (pr.y >= pr.h) return 1;
    } while (!last && !zs.err);
    return pr.y > 0;
}
static int png_decode(const uint8_t *d, uint32_t n)
{
    uint32_t p = 8; int ch;
    huff_t *lit, *dist;
    web_memset(&pr, 0, sizeof pr);
    pr.trns_gray = pr.trns_r = -1;
    pr.w = (int)be32(d + 16); pr.h = (int)be32(d + 20); pr.depth = d[24]; pr.ctype = d[25];
    for (ch = 0; ch < 256; ++ch) pr.trns[ch] = 255;
    ch = pr.ctype == 0 ? 1 : pr.ctype == 2 ? 3 : pr.ctype == 3 ? 1 : pr.ctype == 4 ? 2 : pr.ctype == 6 ? 4 : 0;
    if (!ch || (pr.depth != 1 && pr.depth != 2 && pr.depth != 4 && pr.depth != 8 && pr.depth != 16)) return 0;
    pr.bpp = ch * pr.depth / 8; if (pr.bpp < 1) pr.bpp = 1;
    pr.stride = ((uint32_t)pr.w * (uint32_t)ch * (uint32_t)pr.depth + 7u) / 8u;
    /* PLTE and tRNS come before IDAT */
    while (p + 8u <= n) {
        uint32_t len = be32(d + p); const uint8_t *t = d + p + 4;
        if (t[0] == 'P' && t[1] == 'L' && t[2] == 'T' && t[3] == 'E') { pr.plte = d + p + 8; pr.nplte = len / 3u; }
        else if (t[0] == 't' && t[1] == 'R' && t[2] == 'N' && t[3] == 'S') {
            const uint8_t *v = d + p + 8; uint32_t k;
            if (pr.ctype == 3) for (k = 0; k < len && k < 256u; ++k) pr.trns[k] = v[k];
            else if (pr.ctype == 0 && len >= 2u) pr.trns_gray = (int)(pr.depth == 16 ? v[0] : v[1]);
            else if (pr.ctype == 2 && len >= 6u) { pr.trns_r = v[1]; pr.trns_g = v[3]; pr.trns_b = v[5]; }
        } else if (t[0] == 'I' && t[1] == 'D' && t[2] == 'A' && t[3] == 'T') break;
        p += 12u + len;
    }
    if (p + 8u > n) return 0;
    if (pr.ctype == 3 && !pr.plte) return 0;
    pr.cur = (uint8_t *)salloc(pr.stride + 1u); pr.prev = (uint8_t *)salloc(pr.stride + 1u);
    pr.rgba = (uint8_t *)salloc((uint32_t)pr.w * 4u);
    zs.win = (uint8_t *)salloc(32768u);
    lit = (huff_t *)salloc(sizeof(huff_t)); dist = (huff_t *)salloc(sizeof(huff_t));
    if (!pr.cur || !pr.prev || !pr.rgba || !zs.win || !lit || !dist) return 0;
    web_memset(pr.prev, 0, pr.stride + 1u);
    zs.d = d; zs.n = n; zs.p = p + 8u; zs.left = be32(d + p); zs.bits = 0; zs.nbits = 0; zs.wpos = 0; zs.err = 0;
    return inflate_all(lit, dist);
}

/* --- JPEG (baseline) ------------------------------------------------------------------------- */
typedef struct { uint8_t len[256]; uint8_t sym[256]; uint16_t code[256]; uint16_t n; int32_t maxcode[18]; int16_t valptr[17]; uint16_t mincode[17]; } jhuff_t;
static struct {
    const uint8_t *d; uint32_t n, p;
    uint32_t bits; int nbits; int marker;
    uint16_t q[4][64];
    jhuff_t *hdc, *hac;              /* [4] each */
    int w, h, nc, hmax, vmax, restart;
    struct { int id, hs, vs, tq, td, ta, pred; uint8_t *band; int bw; } c[3];
} js;
static const uint8_t zz[64] = {0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};
static void jh_build(jhuff_t *h, const uint8_t *counts, const uint8_t *syms)
{
    int l, i, k = 0; unsigned code = 0;
    for (l = 1; l <= 16; ++l) {
        h->valptr[l] = (int16_t)k; h->mincode[l] = (uint16_t)code;
        for (i = 0; i < counts[l - 1]; ++i) { h->sym[k] = syms[k]; ++k; ++code; }
        h->maxcode[l] = counts[l - 1] ? (int32_t)(code - 1u) : -1;
        code <<= 1;
    }
    h->maxcode[17] = 0x7fffffff;
    h->n = (uint16_t)k;
}
static int jbit(void)
{
    if (!js.nbits) {
        uint8_t b;
        if (js.marker || js.p >= js.n) { js.bits = 0; js.nbits = 8; }
        else {
            b = js.d[js.p++];
            if (b == 0xff) {
                uint8_t c = js.p < js.n ? js.d[js.p] : 0;
                if (c == 0) ++js.p;
                else { js.marker = c; b = 0; --js.p; }
            }
            js.bits = b; js.nbits = 8;
        }
    }
    --js.nbits;
    return (int)(js.bits >> js.nbits) & 1;
}
static int jbits(int k) { int v = 0; while (k--) v = v << 1 | jbit(); return v; }
static int jdecode(const jhuff_t *h)
{
    int l, code = 0;
    for (l = 1; l <= 16; ++l) {
        code = code << 1 | jbit();
        if (h->maxcode[l] >= 0 && code <= h->maxcode[l] && code >= (int)h->mincode[l]) return h->sym[h->valptr[l] + code - h->mincode[l]];
    }
    return 0;
}
static int jextend(int v, int t) { return t && v < (1 << (t - 1)) ? v - (1 << t) + 1 : v; }
/* integer IDCT (separable, 12-bit fixed point cosines) */
static const int16_t cosv[8][8] = {
    {2896,4017,3784,3406,2896,2276,1567,799},{2896,3406,1567,-799,-2896,-4017,-3784,-2276},
    {2896,2276,-1567,-4017,-2896,799,3784,3406},{2896,799,-3784,-2276,2896,3406,-1567,-4017},
    {2896,-799,-3784,2276,2896,-3406,-1567,4017},{2896,-2276,-1567,4017,-2896,-799,3784,-3406},
    {2896,-3406,1567,799,-2896,4017,-3784,2276},{2896,-4017,3784,-3406,2896,-2276,1567,-799}};
static void idct(int32_t *blk, uint8_t *out, int stride)
{
    int32_t tmp[64]; int x, y, u;
    for (y = 0; y < 8; ++y) {
        const int32_t *r = blk + y * 8;
        if (!(r[1] | r[2] | r[3] | r[4] | r[5] | r[6] | r[7])) {
            int32_t v = r[0] * 2896 >> 3;
            for (x = 0; x < 8; ++x) tmp[y * 8 + x] = v;
            continue;
        }
        for (x = 0; x < 8; ++x) { int32_t s = 0; for (u = 0; u < 8; ++u) if (r[u]) s += r[u] * cosv[x][u]; tmp[y * 8 + x] = s >> 3; }
    }
    for (x = 0; x < 8; ++x) for (y = 0; y < 8; ++y) {
        int32_t s = 0; int v;
        for (u = 0; u < 8; ++u) s += (tmp[u * 8 + x] >> 4) * cosv[y][u];
        v = (int)(((s + (1 << 18)) >> 19) + 128);
        out[y * stride + x] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}
static int jpeg_decode(const uint8_t *d, uint32_t n)
{
    uint32_t p = 2;
    uint8_t *rgba;
    int i;
    web_memset(&js, 0, sizeof js);
    js.d = d; js.n = n;
    js.hdc = (jhuff_t *)salloc(4u * sizeof(jhuff_t)); js.hac = (jhuff_t *)salloc(4u * sizeof(jhuff_t));
    if (!js.hdc || !js.hac) return 0;
    for (;;) {
        unsigned m, len;
        while (p < n && d[p] != 0xff) ++p;
        while (p < n && d[p] == 0xff) ++p;
        if (p + 2u >= n) return 0;
        m = d[p++];
        if (m == 0xd8 || (m >= 0xd0 && m <= 0xd7)) continue;
        if (m == 0xd9) return 0;
        len = be16(d + p);
        if (p + len > n) return 0;
        if (m == 0xdb) {
            uint32_t q = p + 2u;
            while (q < p + len) {
                int pq = d[q] >> 4, tq = d[q] & 3, k; ++q;
                for (k = 0; k < 64; ++k) { js.q[tq][zz[k]] = pq ? (uint16_t)be16(d + q + 2u * (unsigned)k) : d[q + (unsigned)k]; }
                q += pq ? 128u : 64u;
            }
        } else if (m == 0xc4) {
            uint32_t q = p + 2u;
            while (q + 17u <= p + len) {
                int tc = d[q] >> 4, th = d[q] & 3, cnt = 0, k;
                for (k = 0; k < 16; ++k) cnt += d[q + 1u + (unsigned)k];
                if (cnt > 256) return 0;
                jh_build(tc ? &js.hac[th] : &js.hdc[th], d + q + 1u, d + q + 17u);
                q += 17u + (unsigned)cnt;
            }
        } else if (m == 0xc0 || m == 0xc1) {
            js.h = (int)be16(d + p + 3); js.w = (int)be16(d + p + 5); js.nc = d[p + 7];
            if (d[p + 2] != 8 || (js.nc != 1 && js.nc != 3)) return 0;
            for (i = 0; i < js.nc; ++i) {
                js.c[i].id = d[p + 8u + 3u * (unsigned)i]; js.c[i].hs = d[p + 9u + 3u * (unsigned)i] >> 4;
                js.c[i].vs = d[p + 9u + 3u * (unsigned)i] & 15; js.c[i].tq = d[p + 10u + 3u * (unsigned)i] & 3;
                if (js.c[i].hs < 1 || js.c[i].hs > 4 || js.c[i].vs < 1 || js.c[i].vs > 4) return 0;
                if (js.c[i].hs > js.hmax) js.hmax = js.c[i].hs;
                if (js.c[i].vs > js.vmax) js.vmax = js.c[i].vs;
            }
            if (js.nc == 1) { js.c[0].hs = js.c[0].vs = js.hmax = js.vmax = 1; }
        } else if (m == 0xdd) js.restart = (int)be16(d + p + 2);
        else if (m == 0xda) {
            int ns = d[p + 2], k;
            if (!js.w) return 0;
            for (k = 0; k < ns; ++k) {
                int id = d[p + 3u + 2u * (unsigned)k], t = d[p + 4u + 2u * (unsigned)k];
                for (i = 0; i < js.nc; ++i) if (js.c[i].id == id) { js.c[i].td = t >> 4 & 3; js.c[i].ta = t & 3; }
            }
            if (ns != js.nc) return 0;                /* non-interleaved scans: progressive-like, no */
            p += len;
            break;
        } else if (m >= 0xc2 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) return 0;
        p += len;
    }
    js.p = p;
    {
        int mcuw = 8 * js.hmax, mcuh = 8 * js.vmax;
        int mx = (js.w + mcuw - 1) / mcuw, my = (js.h + mcuh - 1) / mcuh, x, y, c, todo = js.restart;
        int32_t blk[64];
        rgba = (uint8_t *)salloc((uint32_t)js.w * 4u);
        if (!rgba) return 0;
        for (c = 0; c < js.nc; ++c) {
            js.c[c].bw = mx * js.c[c].hs * 8;
            js.c[c].band = (uint8_t *)salloc((uint32_t)js.c[c].bw * (uint32_t)(js.c[c].vs * 8));
            if (!js.c[c].band) return 0;
        }
        for (y = 0; y < my; ++y) {
            int r;
            for (x = 0; x < mx; ++x) {
                if (js.restart && !todo) {
                    /* RSTn: realign, reset predictions */
                    js.nbits = 0; js.marker = 0;
                    while (js.p + 1u < js.n && !(js.d[js.p] == 0xff && js.d[js.p + 1] >= 0xd0 && js.d[js.p + 1] <= 0xd7)) ++js.p;
                    js.p += 2;
                    for (c = 0; c < js.nc; ++c) js.c[c].pred = 0;
                    todo = js.restart;
                }
                for (c = 0; c < js.nc; ++c) {
                    int bh, bv;
                    for (bv = 0; bv < js.c[c].vs; ++bv) for (bh = 0; bh < js.c[c].hs; ++bh) {
                        int t, k; const uint16_t *q = js.q[js.c[c].tq];
                        web_memset(blk, 0, sizeof blk);
                        t = jdecode(&js.hdc[js.c[c].td]);
                        js.c[c].pred += jextend(jbits(t), t);
                        blk[0] = js.c[c].pred * q[0];
                        for (k = 1; k < 64;) {
                            int rs = jdecode(&js.hac[js.c[c].ta]), run = rs >> 4, sz = rs & 15;
                            if (!sz) { if (run != 15) break; k += 16; continue; }
                            k += run;
                            if (k > 63) break;
                            blk[zz[k]] = jextend(jbits(sz), sz) * q[zz[k]];
                            ++k;
                        }
                        idct(blk, js.c[c].band + (uint32_t)(bv * 8) * (uint32_t)js.c[c].bw + (uint32_t)((x * js.c[c].hs + bh) * 8), js.c[c].bw);
                    }
                }
                if (js.restart) --todo;
            }
            /* colour-convert this band */
            for (r = 0; r < mcuh && y * mcuh + r < js.h; ++r) {
                int px;
                for (px = 0; px < js.w; ++px) {
                    uint8_t *o = rgba + (uint32_t)px * 4u;
                    int Y = js.c[0].band[(uint32_t)(r * js.c[0].vs / js.vmax) * (uint32_t)js.c[0].bw + (uint32_t)(px * js.c[0].hs / js.hmax)];
                    if (js.nc == 3) {
                        int cb = js.c[1].band[(uint32_t)(r * js.c[1].vs / js.vmax) * (uint32_t)js.c[1].bw + (uint32_t)(px * js.c[1].hs / js.hmax)] - 128;
                        int cr = js.c[2].band[(uint32_t)(r * js.c[2].vs / js.vmax) * (uint32_t)js.c[2].bw + (uint32_t)(px * js.c[2].hs / js.hmax)] - 128;
                        int R = Y + ((91881 * cr) >> 16), G = Y - ((22554 * cb + 46802 * cr) >> 16), B = Y + ((116130 * cb) >> 16);
                        o[0] = (uint8_t)(R < 0 ? 0 : R > 255 ? 255 : R); o[1] = (uint8_t)(G < 0 ? 0 : G > 255 ? 255 : G); o[2] = (uint8_t)(B < 0 ? 0 : B > 255 ? 255 : B);
                    } else o[0] = o[1] = o[2] = (uint8_t)Y;
                    o[3] = 255;
                }
                sink_row(y * mcuh + r, rgba);
            }
        }
    }
    return 1;
}

int wimg_decode(const uint8_t *d, uint32_t n, uint8_t *out, int dw, int dh, uint8_t bg, void *scratch, uint32_t scratch_bytes)
{
    int w, h, t = wimg_probe(d, n, &w, &h), x;
    if (t != WIMG_GIF && t != WIMG_PNG && t != WIMG_JPEG) return 0;
    if (!npal || dw <= 0 || dh <= 0) return 0;
    sc = (uint8_t *)scratch; sc_left = scratch_bytes;
    sk.sw = w; sk.sh = h; sk.dw = dw; sk.dh = dh; sk.out = out; sk.bg = bg;
    sk.xmap = (uint16_t *)salloc((uint32_t)dw * 2u);
    if (!sk.xmap) return 0;
    for (x = 0; x < dw; ++x) sk.xmap[x] = (uint16_t)((int32_t)x * w / dw);
    web_memset(out, bg, (uint32_t)dw * (uint32_t)dh);       /* a short file leaves the rest empty */
    if (t == WIMG_GIF) return gif_decode(d, n);
    if (t == WIMG_PNG) return png_decode(d, n);
    return jpeg_decode(d, n);
}
