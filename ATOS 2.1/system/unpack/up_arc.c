/* up_arc.c - ARC (methods 1-4, 8, 9) and ZOO (methods 0, 1, 2) archives.
   Written from the formats as described by the ARC 5.21 and ZOO 2.10
   sources: RLE90, squeeze (Huffman tree), crunch (12-bit LZW in code
   groups) and squash (13-bit LZW); ZOO LZW = 13-bit with CLEAR/EOF codes. */
#include "up.h"

static char path[300];

/* ---- RLE90 (DLE = 0x90) -------------------------------------------------------- */
typedef struct { uint8_t *out; uint32_t o, cap; int state; uint8_t last; } rle_t;
static void rle_put(rle_t *r, uint8_t c)
{
    if (r->state) {
        r->state = 0;
        if (c == 0) { if (r->o < r->cap) r->out[r->o++] = 0x90; r->last = 0x90; }
        else { unsigned k = (unsigned)c - 1u; while (k-- && r->o < r->cap) r->out[r->o++] = r->last; }
        return;
    }
    if (c == 0x90) { r->state = 1; return; }
    if (r->o < r->cap) r->out[r->o++] = c;
    r->last = c;
}

/* ---- squeeze: node table + bit stream, then RLE ----------------------------------- */
static int32_t unsqueeze(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t cap)
{
    unsigned nodes; const uint8_t *tab; uint32_t p, bitpos = 0, bits; rle_t r;
    if (n < 2u) return UP_E_FORMAT;
    nodes = up_le16(in);
    if (nodes > 256u || 2u + nodes * 4u > n) return UP_E_FORMAT;
    tab = in + 2; p = 2u + nodes * 4u; bits = (n - p) * 8u;
    r.out = out; r.o = 0; r.cap = cap; r.state = 0; r.last = 0;
    if (!nodes) return 0;
    while (r.o < cap) {
        int node = 0;
        do {
            unsigned bit;
            if (bitpos >= bits) return (int32_t)r.o;
            bit = (in[p + (bitpos >> 3)] >> (bitpos & 7u)) & 1u; ++bitpos;
            node = (int16_t)up_le16(tab + node * 4 + bit * 2);
            if (node >= (int)nodes) return UP_E_FORMAT;
        } while (node >= 0);
        node = -(node + 1);
        if (node == 256) break;                       /* SPEOF */
        rle_put(&r, (uint8_t)node);
    }
    return (int32_t)r.o;
}

/* ---- LZW, ARC flavour (compress 4.0 code groups) ----------------------------------- */
typedef struct {
    uint16_t prefix[8192]; uint8_t suffix[8192]; uint8_t stack[8192];
} lzw_t;
static int32_t arc_lzw(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t cap, int squash)
{
    lzw_t *z; unsigned maxbits = squash ? 13u : 12u, nbits = 9, maxcode = 511, maxmax, free_ent = 257;
    uint32_t ip = 0, o = 0; uint8_t buf[16]; int bsize = 0, off = 0, clear = 0;
    int code, oldcode, incode, finchar; rle_t r;
    if (!squash) { if (!n || in[0] != 12) return UP_E_FORMAT; ip = 1; }
    z = (lzw_t *)up_alloc(sizeof(lzw_t));
    if (!z) return UP_E_MEM;
    up_memset(z, 0, sizeof(lzw_t));
    maxmax = 1u << maxbits;
    r.out = out; r.o = 0; r.cap = cap; r.state = 0; r.last = 0;
    for (code = 0; code < 256; ++code) { z->prefix[code] = 0; z->suffix[code] = (uint8_t)code; }
#define GETCODE(dst) do {                                                            \
        if (clear || off >= bsize || free_ent > maxcode) {                           \
            int k;                                                                   \
            if (free_ent > maxcode) { ++nbits; maxcode = nbits == maxbits ? maxmax : (1u << nbits) - 1u; } \
            if (clear) { nbits = 9; maxcode = 511; clear = 0; }                      \
            for (k = 0; k < (int)nbits && ip < n; ++k) buf[k] = in[ip++];            \
            if (k <= 0) { dst = -1; break; }                                         \
            off = 0; bsize = (k << 3) - ((int)nbits - 1);                            \
        }                                                                            \
        {   int ro = off, bitsleft = (int)nbits; const uint8_t *bp = buf + (ro >> 3); unsigned v; \
            ro &= 7; v = (unsigned)(*bp++ >> ro); bitsleft -= 8 - ro; ro = 8 - ro;   \
            if (bitsleft >= 8) { v |= (unsigned)*bp++ << ro; ro += 8; bitsleft -= 8; } \
            if (bitsleft > 0) v |= (unsigned)(*bp & ((1u << bitsleft) - 1u)) << ro;    \
            off += (int)nbits; dst = (int)(v & (maxmax - 1u)); }                       \
    } while (0)
    GETCODE(oldcode);
    if (oldcode < 0) { up_free(z); return 0; }
    finchar = oldcode;
    if (squash) { if (o < cap) out[o++] = (uint8_t)finchar; } else rle_put(&r, (uint8_t)finchar);
    for (;;) {
        unsigned sp = 0;
        GETCODE(code);
        if (code < 0) break;
        if (code == 256) {
            for (incode = 0; incode < 256; ++incode) z->prefix[incode] = 0;
            clear = 1; free_ent = 256;
            GETCODE(code);
            if (code < 0) break;
        }
        incode = code;
        if ((unsigned)code >= free_ent) {
            if ((unsigned)code > free_ent) break;     /* corrupt */
            z->stack[sp++] = (uint8_t)finchar; code = oldcode;
        }
        while (code >= 256 && sp < 8190u) { z->stack[sp++] = z->suffix[code]; code = z->prefix[code]; }
        z->stack[sp++] = (uint8_t)(finchar = z->suffix[code]);
        while (sp) { uint8_t c = z->stack[--sp]; if (squash) { if (o < cap) out[o++] = c; } else rle_put(&r, c); }
        if (free_ent < maxmax) { z->prefix[free_ent] = (uint16_t)oldcode; z->suffix[free_ent] = (uint8_t)finchar; ++free_ent; }
        oldcode = incode;
        if (((squash ? o : r.o) & 0x3fffu) < 64u) up_poll();
    }
#undef GETCODE
    up_free(z);
    return (int32_t)(squash ? o : r.o);
}

int up_arc(const uint8_t *d, uint32_t n, up_sink_t *s)
{
    uint32_t p = 0;
    while (p + 2u <= n) {
        unsigned method, k; uint32_t csize, osize, data; uint16_t crc; char name[14];
        if (d[p] != 0x1a) { /* skip junk like ARC does */ if (!p) return UP_E_FORMAT; ++p; continue; }
        method = d[p + 1];
        if (method == 0) break;
        if (p + (method == 1 ? 25u : 29u) > n) return UP_E_FORMAT;
        for (k = 0; k < 13u && d[p + 2 + k]; ++k) name[k] = (char)d[p + 2 + k];
        name[k] = 0;
        csize = up_le32(d + p + 15); crc = up_le16(d + p + 23);
        if (method == 1) { osize = csize; data = p + 25u; }    /* old stored header has no length */
        else { osize = up_le32(d + p + 25); data = p + 29u; }
        if (data > n || n - data < csize) return UP_E_FORMAT;
        p = data + csize;
        up_cleanpath(path, sizeof path, name, k);
        if (!path[0]) continue;
        if (method == 30 || method == 31) { s->skip(s, path, UP_WHY_METHOD); continue; }    /* ARC 6 dirs */
        if (method > 9 || (method >= 5 && method <= 7)) { s->skip(s, path, UP_WHY_METHOD); continue; }
        if (s->listing) { if (s->file(s, path, 0, osize) < 0) return UP_E_ABORT; continue; }
        {
            uint8_t *out = (uint8_t *)up_alloc(osize + 1u); int32_t got; int rr;
            rle_t r;
            if (s->begin) s->begin(s, path, osize); 
            if (!out) { s->skip(s, path, UP_WHY_MEM); continue; }
            switch (method) {
            case 1: case 2: got = csize < osize ? UP_E_FORMAT : (up_memcpy(out, d + data, osize), (int32_t)osize); break;
            case 3:
                r.out = out; r.o = 0; r.cap = osize; r.state = 0; r.last = 0;
                for (k = 0; k < csize; ++k) rle_put(&r, d[data + k]);
                got = (int32_t)r.o; break;
            case 4: got = unsqueeze(d + data, csize, out, osize); break;
            case 8: got = arc_lzw(d + data, csize, out, osize, 0); break;
            default: got = arc_lzw(d + data, csize, out, osize, 1); break;
            }
            if (got != (int32_t)osize) { up_free(out); s->skip(s, path, got == UP_E_MEM ? UP_WHY_MEM : UP_WHY_CORRUPT); continue; }
            if (up_crc16(0, out, osize) != crc) { up_free(out); s->skip(s, path, UP_WHY_CRC); continue; }
            rr = s->file(s, path, out, osize);
            up_free(out);
            if (rr < 0) return UP_E_ABORT;
        }
    }
    return 0;
}

/* ---- ZOO ------------------------------------------------------------------------ */
static int32_t zoo_lzd(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t cap)
{
    lzw_t *z = (lzw_t *)up_alloc(sizeof(lzw_t));
    uint32_t bit = 0, o = 0, total = n * 8u; unsigned nbits = 9, maxcode = 512, freec = 258;
    int cur, old = 0, fin = 0, in_code; unsigned k = 0;
    if (!z) return UP_E_MEM;
    up_memset(z, 0, sizeof(lzw_t));
    for (;;) {
        unsigned sp = 0; uint32_t v;
        if (bit + nbits > total) break;
        v = (uint32_t)in[bit >> 3] | ((uint32_t)(((bit >> 3) + 1u) < n ? in[(bit >> 3) + 1] : 0) << 8) |
            ((uint32_t)(((bit >> 3) + 2u) < n ? in[(bit >> 3) + 2] : 0) << 16);
        cur = (int)((v >> (bit & 7u)) & ((1u << nbits) - 1u));
        bit += nbits;
        if (cur == 257) break;                      /* Z_EOF */
        if (cur == 256) {                           /* CLEAR: next code is a literal */
            nbits = 9; maxcode = 512; freec = 258;
            if (bit + nbits > total) break;
            v = (uint32_t)in[bit >> 3] | ((uint32_t)(((bit >> 3) + 1u) < n ? in[(bit >> 3) + 1] : 0) << 8) |
                ((uint32_t)(((bit >> 3) + 2u) < n ? in[(bit >> 3) + 2] : 0) << 16);
            cur = (int)((v >> (bit & 7u)) & 511u); bit += 9;
            if (cur == 257) break;
            fin = k = (unsigned)cur; old = cur;
            if (o < cap) out[o++] = (uint8_t)cur;
            continue;
        }
        in_code = cur;
        if ((unsigned)cur >= freec) { cur = old; z->stack[sp++] = (uint8_t)fin; }
        while (cur > 255 && cur < 8192 && sp < 8190u) { z->stack[sp++] = z->suffix[cur]; cur = z->prefix[cur]; }
        if (cur > 255) break;
        k = (unsigned)(fin = cur);
        z->stack[sp++] = (uint8_t)k;
        while (sp) { uint8_t c = z->stack[--sp]; if (o < cap) out[o++] = c; }
        if (freec < 8192u) { z->suffix[freec] = (uint8_t)k; z->prefix[freec] = (uint16_t)old; ++freec; }
        if (freec >= maxcode && nbits < 13u) { ++nbits; maxcode <<= 1; }
        old = in_code;
        if ((o & 0x3fffu) < 64u) up_poll();
    }
    up_free(z);
    return (int32_t)o;
}
int up_zoo(const uint8_t *d, uint32_t n, up_sink_t *s)
{
    uint32_t p;
    if (n < 42u || up_le32(d + 20) != 0xfdc4a7dcu) return UP_E_FORMAT;
    p = up_le32(d + 24);
    while (p && p + 51u <= n) {
        unsigned type, method, k; uint32_t next, off, osize, csize; uint16_t crc;
        char full[600]; unsigned o = 0;
        if (up_le32(d + p) != 0xfdc4a7dcu) return UP_E_FORMAT;
        type = d[p + 4]; method = d[p + 5];
        next = up_le32(d + p + 6); off = up_le32(d + p + 10);
        crc = up_le16(d + p + 18); osize = up_le32(d + p + 20); csize = up_le32(d + p + 24);
        if (!next) break;                           /* end-of-archive entry */
        {
            unsigned deleted = d[p + 30];
            char shortn[14];
            for (k = 0; k < 13u && d[p + 38 + k]; ++k) shortn[k] = (char)d[p + 38 + k];
            shortn[k] = 0;
            if (type == 2 && p + 56u <= n) {
                unsigned vlen = up_le16(d + p + 51), nl = d[p + 56], dl = d[p + 57];
                if (vlen && p + 58u + nl + dl <= n) {
                    for (k = 0; k < dl && o < 590u; ++k) { char c = (char)d[p + 58 + nl + k]; if (!c) break; full[o++] = c; }
                    if (o) full[o++] = '/';
                    if (nl) { for (k = 0; k < nl && o < 598u; ++k) { char c = (char)d[p + 58 + k]; if (!c) break; full[o++] = c; } }
                    else for (k = 0; shortn[k]; ++k) full[o++] = shortn[k];
                } else for (k = 0; shortn[k]; ++k) full[o++] = shortn[k];
            } else for (k = 0; shortn[k]; ++k) full[o++] = shortn[k];
            up_cleanpath(path, sizeof path, full, o);
            p = next;
            if (deleted || !path[0]) continue;
        }
        if (off > n || n - off < csize) { s->skip(s, path, UP_WHY_CORRUPT); continue; }
        if (method > 2) { s->skip(s, path, UP_WHY_METHOD); continue; }
        if (s->listing) { if (s->file(s, path, 0, osize) < 0) return UP_E_ABORT; continue; }
        {
            uint8_t *out = (uint8_t *)up_alloc(osize + 1u); int32_t got; int rr;
            if (s->begin) s->begin(s, path, osize); 
            if (!out) { s->skip(s, path, UP_WHY_MEM); continue; }
            if (method == 0) got = csize < osize ? UP_E_FORMAT : (up_memcpy(out, d + off, osize), (int32_t)osize);
            else if (method == 1) got = zoo_lzd(d + off, csize, out, osize);
            else got = up_lzh_decode(5, d + off, csize, out, osize);
            if (got != (int32_t)osize) { up_free(out); s->skip(s, path, got == UP_E_MEM ? UP_WHY_MEM : UP_WHY_CORRUPT); continue; }
            if (up_crc16(0, out, osize) != crc) { up_free(out); s->skip(s, path, UP_WHY_CRC); continue; }
            rr = s->file(s, path, out, osize);
            up_free(out);
            if (rr < 0) return UP_E_ABORT;
        }
    }
    return 0;
}
