/* up_lzh.c - LHA/LZH archives (header levels 0-2), methods -lh0- -lh1-
   -lh4- -lh5- -lh6- -lh7- -lz4- -lhd-.  The static-Huffman decoder is also
   used by ZOO method 2 (lh5).  Written from the format description
   (LHa header.doc, Okumura's LZHUF/ar002 algorithms). */
#include "up.h"

/* ---- MSB-first bit reader ---------------------------------------------------- */
typedef struct { const uint8_t *p, *end; uint32_t bb; int bc; int over; } mbits_t;
static void mfill(mbits_t *b)
{
    while (b->bc <= 24) {
        uint32_t v;
        if (b->p < b->end) v = *b->p++; else { v = 0; ++b->over; }
        b->bb |= v << (24 - b->bc); b->bc += 8;
    }
}
static unsigned mpeek(mbits_t *b, unsigned n) { if (b->bc < (int)n) mfill(b); return (unsigned)(b->bb >> (32u - n)); }
static void mskip(mbits_t *b, unsigned n) { if (b->bc < (int)n) mfill(b); b->bb <<= n; b->bc -= (int)n; }
static unsigned mget(mbits_t *b, unsigned n) { unsigned v; if (!n) return 0; v = mpeek(b, n); mskip(b, n); return v; }

/* ---- canonical Huffman, MSB-first, 10-bit lookup ------------------------------ */
#define MFB 10u
typedef struct {
    uint16_t fast[1u << MFB];
    uint16_t count[17];
    uint16_t sym[512];
    int single;                    /* -1, or the only symbol (zero-length code) */
} mhuff_t;
static int mbuild(mhuff_t *h, const uint8_t *len, unsigned n)
{
    uint16_t offs[18]; unsigned i, l, code = 0, k = 0;
    h->single = -1;
    for (i = 0; i < 17u; ++i) h->count[i] = 0;
    for (i = 0; i < n; ++i) { if (len[i] > 16u) return -1; h->count[len[i]]++; }
    h->count[0] = 0;
    {   int left = 1;                       /* over-subscribed code = corrupt */
        for (l = 1; l <= 16u; ++l) { left <<= 1; left -= h->count[l]; if (left < 0) return -1; }
    }
    offs[1] = 0;
    for (l = 1; l < 16u; ++l) offs[l + 1] = (uint16_t)(offs[l] + h->count[l]);
    for (i = 0; i < n; ++i) if (len[i]) h->sym[offs[len[i]]++] = (uint16_t)i;
    for (i = 0; i < (1u << MFB); ++i) h->fast[i] = 0;
    for (l = 1; l <= MFB; ++l) {
        unsigned c;
        for (c = 0; c < h->count[l]; ++c, ++k, ++code) {
            unsigned x, base = code << (MFB - l);
            for (x = 0; x < (1u << (MFB - l)); ++x) h->fast[base + x] = (uint16_t)((h->sym[k] << 5) | l);
        }
        code <<= 1;
    }
    return 0;
}
static int mdecode(mbits_t *b, const mhuff_t *h)
{
    uint16_t e; unsigned len; int code = 0, first = 0, index = 0; uint32_t w;
    if (h->single >= 0) return h->single;
    e = h->fast[mpeek(b, MFB)];
    if (e) { mskip(b, e & 31u); return e >> 5; }
    w = mpeek(b, 16);
    for (len = 1; len <= 16u; ++len) {
        int count;
        code |= (int)((w >> (16u - len)) & 1u);
        count = h->count[len];
        if (code - count < first) { mskip(b, len); return h->sym[index + (code - first)]; }
        index += count; first += count; first <<= 1; code <<= 1;
    }
    return -1;
}

/* ---- -lh4- .. -lh7- (static Huffman, ar002 block format) ---------------------- */
#define NC 510u
#define NT 19u
typedef struct { mhuff_t c, pt; uint8_t clen[NC], ptlen[NT + 1]; } st1_t;

static int read_pt_len(mbits_t *b, st1_t *s, unsigned nn, unsigned nbit, int special, mhuff_t *dst, uint8_t *lens)
{
    unsigned n = mget(b, nbit), i = 0;
    if (n == 0) {
        unsigned c = mget(b, nbit);
        for (i = 0; i < nn; ++i) lens[i] = 0;
        mbuild(dst, lens, nn); dst->single = (int)(c < nn ? c : 0);
        return 0;
    }
    if (n > nn) return -1;
    while (i < n) {
        unsigned c = mpeek(b, 3);
        if (c == 7) {
            uint32_t m = 1u << 12; unsigned w = mpeek(b, 16);
            while ((w & m) && c < 17u) { m >>= 1; ++c; }
            if (c > 16u) return -1;
            mskip(b, c - 3u);
        } else mskip(b, 3);
        lens[i++] = (uint8_t)c;
        if ((int)i == special) {
            unsigned z = mget(b, 2);
            while (z-- && i < nn) lens[i++] = 0;
        }
    }
    while (i < nn) lens[i++] = 0;
    (void)s;
    return mbuild(dst, lens, nn);
}
static int read_c_len(mbits_t *b, st1_t *s)
{
    unsigned n = mget(b, 9), i = 0;
    if (n == 0) {
        unsigned c = mget(b, 9);
        for (i = 0; i < NC; ++i) s->clen[i] = 0;
        mbuild(&s->c, s->clen, NC); s->c.single = (int)(c < NC ? c : 0);
        return 0;
    }
    if (n > NC) return -1;
    while (i < n) {
        int c = mdecode(b, &s->pt);
        if (c < 0) return -1;
        if (c <= 2) {
            unsigned z = c == 0 ? 1u : c == 1 ? mget(b, 4) + 3u : mget(b, 9) + 20u;
            while (z-- && i < NC) s->clen[i++] = 0;
        } else s->clen[i++] = (uint8_t)(c - 2);
    }
    while (i < NC) s->clen[i++] = 0;
    return mbuild(&s->c, s->clen, NC);
}
static int32_t lh_static(unsigned dicbit, const uint8_t *in, uint32_t inlen, uint8_t *out, uint32_t outlen)
{
    mbits_t b; uint32_t o = 0, block = 0; unsigned np = dicbit + 1u, pbit = dicbit <= 13u ? 4u : 5u;
    st1_t *s = (st1_t *)up_alloc(sizeof(st1_t));
    mhuff_t *p;
    uint8_t plen[32];
    if (!s) return UP_E_MEM;
    p = (mhuff_t *)up_alloc(sizeof(mhuff_t));
    if (!p) { up_free(s); return UP_E_MEM; }
    b.p = in; b.end = in + inlen; b.bb = 0; b.bc = 0; b.over = 0;
    while (o < outlen) {
        int c;
        if (!block) {
            block = mget(&b, 16);
            if (!block || read_pt_len(&b, s, NT, 5, 3, &s->pt, s->ptlen) < 0 || read_c_len(&b, s) < 0 ||
                read_pt_len(&b, s, np, pbit, -1, p, plen) < 0) { o = 0; goto bad; }
        }
        --block;
        c = mdecode(&b, &s->c);
        if (c < 0) goto bad;
        if (c < 256) out[o++] = (uint8_t)c;
        else {
            uint32_t len = (uint32_t)c - 253u, dist; int j = mdecode(&b, p);
            if (j < 0) goto bad;
            dist = j ? ((1u << (j - 1)) + mget(&b, (unsigned)j - 1u)) : 0;
            dist += 1u;
            if (len > outlen - o) len = outlen - o;
            while (len--) { out[o] = o >= dist ? out[o - dist] : 0x20; ++o; }   /* window starts as spaces */
            if ((o & 0x3fffu) < 300u) up_poll();
        }
        if (b.over > 8) goto bad;
    }
    up_free(p); up_free(s);
    return (int32_t)o;
bad:
    up_free(p); up_free(s);
    return UP_E_FORMAT;
}

/* ---- -lh1- (LZHUF: adaptive Huffman, 4 KB window) ----------------------------- */
#define LN_CHAR 314
#define LT (LN_CHAR * 2 - 1)
#define LR (LT - 1)
typedef struct { uint16_t freq[LT + 1]; int16_t prnt[LT + LN_CHAR], son[LT]; } lzhuf_t;
static void lz_start(lzhuf_t *z)
{
    int i, j;
    for (i = 0; i < LN_CHAR; ++i) { z->freq[i] = 1; z->son[i] = (int16_t)(i + LT); z->prnt[i + LT] = (int16_t)i; }
    i = 0; j = LN_CHAR;
    while (j <= LR) {
        z->freq[j] = (uint16_t)(z->freq[i] + z->freq[i + 1]);
        z->son[j] = (int16_t)i; z->prnt[i] = z->prnt[i + 1] = (int16_t)j;
        i += 2; ++j;
    }
    z->freq[LT] = 0xffff; z->prnt[LR] = 0;
}
static void lz_reconst(lzhuf_t *z)
{
    int i, j, k; unsigned f, l;
    for (i = j = 0; i < LT; ++i)
        if (z->son[i] >= LT) { z->freq[j] = (uint16_t)((z->freq[i] + 1u) / 2u); z->son[j] = z->son[i]; ++j; }
    for (i = 0, j = LN_CHAR; j < LT; i += 2, ++j) {
        k = i + 1; f = z->freq[j] = (uint16_t)(z->freq[i] + z->freq[k]);
        for (k = j - 1; f < z->freq[k]; --k) {}
        ++k;
        l = (unsigned)(j - k);
        { int m; for (m = j; m > k; --m) { z->freq[m] = z->freq[m - 1]; z->son[m] = z->son[m - 1]; } }
        (void)l;
        z->freq[k] = (uint16_t)f; z->son[k] = (int16_t)i;
    }
    for (i = 0; i < LT; ++i) {
        if ((k = z->son[i]) >= LT) z->prnt[k] = (int16_t)i;
        else z->prnt[k] = z->prnt[k + 1] = (int16_t)i;
    }
}
static void lz_update(lzhuf_t *z, int c)
{
    int i, j, k, l;
    if (z->freq[LR] == 0x8000u) lz_reconst(z);
    c = z->prnt[c + LT];
    do {
        k = ++z->freq[c];
        if (k > z->freq[l = c + 1]) {
            while (k > z->freq[++l]) {}
            --l;
            z->freq[c] = z->freq[l]; z->freq[l] = (uint16_t)k;
            i = z->son[c]; z->prnt[i] = (int16_t)l; if (i < LT) z->prnt[i + 1] = (int16_t)l;
            j = z->son[l]; z->son[l] = (int16_t)i;
            z->prnt[j] = (int16_t)c; if (j < LT) z->prnt[j + 1] = (int16_t)c;
            z->son[c] = (int16_t)j;
            c = l;
        }
    } while ((c = z->prnt[c]) != 0);
}
static const uint8_t lzd_len_bound[6] = {0x20, 0x50, 0x90, 0xc0, 0xf0, 0xff};   /* d_len 3..8 ranges */
static int32_t lh1(const uint8_t *in, uint32_t inlen, uint8_t *out, uint32_t outlen)
{
    mbits_t b; uint32_t o = 0;
    lzhuf_t *z = (lzhuf_t *)up_alloc(sizeof(lzhuf_t));
    if (!z) return UP_E_MEM;
    b.p = in; b.end = in + inlen; b.bb = 0; b.bc = 0; b.over = 0;
    lz_start(z);
    while (o < outlen) {
        int c = z->son[LR];
        while (c < LT) { c += (int)mget(&b, 1); c = z->son[c]; }
        c -= LT;
        lz_update(z, c);
        if (c < 256) out[o++] = (uint8_t)c;
        else {
            /* fixed position code (LZHUF d_code/d_len, built from the ranges) */
            unsigned i = mget(&b, 8), dcode, dl, j;
            if (i < 0x20u) { dcode = 0; dl = 3; }
            else if (i < 0x50u) { dcode = 1u + ((i - 0x20u) >> 4); dl = 4; }
            else if (i < 0x90u) { dcode = 4u + ((i - 0x50u) >> 3); dl = 5; }
            else if (i < 0xc0u) { dcode = 12u + ((i - 0x90u) >> 2); dl = 6; }
            else if (i < 0xf0u) { dcode = 24u + ((i - 0xc0u) >> 1); dl = 7; }
            else { dcode = 48u + (i - 0xf0u); dl = 8; }
            for (j = dl - 2u; j; --j) i = (i << 1) | mget(&b, 1);
            {
                uint32_t dist = ((dcode << 6) | (i & 0x3fu)) + 1u, len = (uint32_t)c - 253u;
                if (len > outlen - o) len = outlen - o;
                while (len--) { out[o] = o >= dist ? out[o - dist] : 0x20; ++o; }
            }
        }
        if (b.over > 8) { up_free(z); return UP_E_FORMAT; }
        if ((o & 0x3fffu) < 64u) up_poll();
    }
    (void)lzd_len_bound;
    up_free(z);
    return (int32_t)o;
}

/* method: 0 = lh0/lz4, 1 = lh1, 4..7 = lh4..lh7 */
int32_t up_lzh_decode(int method, const uint8_t *in, uint32_t inlen, uint8_t *out, uint32_t outlen)
{
    switch (method) {
    case 0: if (inlen < outlen) return UP_E_FORMAT; up_memcpy(out, in, outlen); return (int32_t)outlen;
    case 1: return lh1(in, inlen, out, outlen);
    case 4: return lh_static(12, in, inlen, out, outlen);
    case 5: return lh_static(13, in, inlen, out, outlen);
    case 6: return lh_static(15, in, inlen, out, outlen);
    case 7: return lh_static(16, in, inlen, out, outlen);
    }
    return UP_E_FORMAT;
}

/* ---- archive walk ------------------------------------------------------------- */
static char path[300], dirpart[256], namepart[256];
static int lh_method(const uint8_t *m)
{
    if (m[0] != '-' || m[4] != '-') return -2;
    if (m[1] == 'l' && m[2] == 'h') {
        if (m[3] == '0') return 0;
        if (m[3] == '1') return 1;
        if (m[3] >= '4' && m[3] <= '7') return m[3] - '0';
        if (m[3] == 'd') return 100;          /* directory */
    }
    if (m[1] == 'l' && m[2] == 'z' && m[3] == '4') return 0;
    return -1;
}
static void ext_headers(const uint8_t *d, uint32_t n, uint32_t p, unsigned next, int level, uint16_t *crc_out)
{
    (void)crc_out;
    while (next) {
        uint32_t sz = next; unsigned t, k, l;
        if (p + sz > n || sz < 3u) return;
        t = d[p];
        l = sz - 3u;                          /* type byte + 2 bytes next size */
        if (level == 2 || level == 1) {
            if (t == 1) { for (k = 0; k < l && k < 255u; ++k) namepart[k] = (char)d[p + 1 + k]; namepart[k] = 0; }
            else if (t == 2) { for (k = 0; k < l && k < 255u; ++k) dirpart[k] = (char)d[p + 1 + k]; dirpart[k] = 0; }
        }
        next = up_le16(d + p + sz - 2u);
        p += sz;
    }
}
int up_lzh(const uint8_t *d, uint32_t n, up_sink_t *s)
{
    uint32_t p = 0;
    while (p + 22u <= n) {
        unsigned level = d[p + 20], hs; int method; uint32_t packed, orig, data, extsize = 0; uint16_t crc;
        int isdir;
        if (d[p] == 0) break;                 /* end of archive */
        method = lh_method(d + p + 2);
        if (method == -2) return p ? 0 : UP_E_FORMAT;
        packed = up_le32(d + p + 7); orig = up_le32(d + p + 11);
        dirpart[0] = namepart[0] = 0;
        if (level == 0 || level == 1) {
            unsigned nl = d[p + 21], k;
            hs = d[p] + 2u;
            if (p + 22u + nl + 2u > n) return UP_E_FORMAT;
            for (k = 0; k < nl && k < 255u; ++k) namepart[k] = (char)d[p + 22 + k];
            namepart[k] = 0;
            crc = up_le16(d + p + 22 + nl);
            if (level == 1) {
                unsigned next = up_le16(d + p + hs - 2u);
                uint32_t q = p + hs;
                while (next) {                /* ext headers count in "packed" */
                    if (q + next > n) return UP_E_FORMAT;
                    extsize += next; q += next;
                    next = up_le16(d + q - 2u);
                }
                ext_headers(d, n, p + hs, up_le16(d + p + hs - 2u), 1, 0);
                if (packed < extsize) return UP_E_FORMAT;
                packed -= extsize;
            }
            data = p + hs + extsize;
        } else if (level == 2) {
            hs = up_le16(d + p);
            crc = up_le16(d + p + 21);
            ext_headers(d, n, p + 26u, up_le16(d + p + 24), 2, 0);
            data = p + hs;
        } else { s->skip(s, "?", UP_WHY_METHOD); return 0; }
        if (data > n || n - data < packed) return UP_E_FORMAT;
        {   /* path = dir + name */
            char full[512]; unsigned o = 0, k;
            for (k = 0; dirpart[k] && o < 500u; ++k) full[o++] = dirpart[k];
            if (o && full[o - 1] != '/' && full[o - 1] != '\\' && (unsigned char)full[o - 1] != 0xffu) full[o++] = '/';
            for (k = 0; namepart[k] && o < 510u; ++k) full[o++] = namepart[k];
            up_cleanpath(path, sizeof path, full, o);
        }
        isdir = method == 100;
        p = data + packed;
        if (!path[0]) continue;
        if (isdir) { if (s->dir(s, path) < 0) return UP_E_ABORT; continue; }
        if (method < 0) { s->skip(s, path, UP_WHY_METHOD); continue; }
        if (s->listing) { if (s->file(s, path, 0, orig) < 0) return UP_E_ABORT; continue; }
        {
            uint8_t *out = (uint8_t *)up_alloc(orig + 1u); int32_t r; int rr;
            if (s->begin) s->begin(s, path, orig); 
            if (!out) { s->skip(s, path, UP_WHY_MEM); continue; }
            r = up_lzh_decode(method, d + data, packed, out, orig);
            if (r != (int32_t)orig) { up_free(out); s->skip(s, path, r == UP_E_MEM ? UP_WHY_MEM : UP_WHY_CORRUPT); continue; }
            if (up_crc16(0, out, orig) != crc) { up_free(out); s->skip(s, path, UP_WHY_CRC); continue; }
            rr = s->file(s, path, out, orig);
            up_free(out);
            if (rr < 0) return UP_E_ABORT;
        }
    }
    return 0;
}
