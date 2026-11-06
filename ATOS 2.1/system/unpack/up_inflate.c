/* up_inflate.c - DEFLATE decoder (RFC 1951) for ZIP and GZIP.
   Output goes straight into the caller's buffer, which is also the window.
   Huffman: 9-bit lookup table, longer codes by the canonical walk. */
#include "up.h"

#define FB 9u
typedef struct {
    uint16_t fast[1u << FB];        /* (symbol << 4) | length, 0 = slow path */
    uint16_t count[16];
    uint16_t sym[320];
} huff_t;

typedef struct {
    const uint8_t *p, *end;
    uint32_t bb; unsigned bc;
    int over;                       /* read past the end */
} bits_t;

static void fill(bits_t *b)
{
    while (b->bc <= 24u) {
        uint32_t v;
        if (b->p < b->end) v = *b->p++; else { v = 0; ++b->over; }
        b->bb |= v << b->bc; b->bc += 8u;
    }
}
static uint32_t getb(bits_t *b, unsigned n)
{
    uint32_t v;
    if (!n) return 0;
    if (b->bc < n) fill(b);
    v = b->bb & ((1u << n) - 1u);
    b->bb >>= n; b->bc -= n;
    return v;
}
static int build(huff_t *h, const uint8_t *len, unsigned n)
{
    uint16_t offs[16]; unsigned i, l; int left = 1;
    for (i = 0; i < 16u; ++i) h->count[i] = 0;
    for (i = 0; i < n; ++i) h->count[len[i]]++;
    h->count[0] = 0;
    for (l = 1; l < 16u; ++l) { left <<= 1; left -= h->count[l]; if (left < 0) return -1; }
    offs[1] = 0;
    for (l = 1; l < 15u; ++l) offs[l + 1] = (uint16_t)(offs[l] + h->count[l]);
    for (i = 0; i < n; ++i) if (len[i]) h->sym[offs[len[i]]++] = (uint16_t)i;
    for (i = 0; i < (1u << FB); ++i) h->fast[i] = 0;
    /* canonical codes, then the bit-reversed index for the LSB-first stream */
    {
        unsigned code = 0, k = 0;
        for (l = 1; l <= FB; ++l) {
            unsigned c;
            for (c = 0; c < h->count[l]; ++c, ++k, ++code) {
                unsigned r = 0, b, x;
                for (b = 0; b < l; ++b) if (code & (1u << b)) r |= 1u << (l - 1u - b);
                for (x = r; x < (1u << FB); x += 1u << l) h->fast[x] = (uint16_t)((h->sym[k] << 4) | l);
            }
            code <<= 1;
        }
    }
    return left;   /* > 0: incomplete (allowed for one-code distance trees) */
}
static int decode(bits_t *b, const huff_t *h)
{
    uint16_t e; unsigned len; int code = 0, first = 0, index = 0;
    if (b->bc < 16u) fill(b);
    e = h->fast[b->bb & ((1u << FB) - 1u)];
    if (e) { b->bb >>= (e & 15u); b->bc -= (e & 15u); return e >> 4; }
    for (len = 1; len < 16u; ++len) {
        int count;
        code |= (int)((b->bb >> (len - 1u)) & 1u);
        count = h->count[len];
        if (code - count < first) { b->bb >>= len; b->bc -= len; return h->sym[index + (code - first)]; }
        index += count; first += count; first <<= 1; code <<= 1;
    }
    return -1;
}

static const uint16_t lbase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const uint8_t  lext[29]  = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const uint16_t dbase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const uint8_t  dext[30]  = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
static const uint8_t  clorder[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};

typedef struct { huff_t lit, dist; uint8_t lens[320]; } inf_state_t;

int32_t up_inflate(const uint8_t *in, uint32_t inlen, uint8_t *out, uint32_t outcap, uint32_t *used)
{
    bits_t b; uint32_t o = 0; int last;
    inf_state_t *st = (inf_state_t *)up_alloc(sizeof(inf_state_t));
    int32_t rc = 0;
    if (!st) return UP_E_MEM;
    b.p = in; b.end = in + inlen; b.bb = 0; b.bc = 0; b.over = 0;
    do {
        unsigned type;
        last = (int)getb(&b, 1);
        type = getb(&b, 2);
        if (type == 0) {
            uint32_t len, nlen;
            b.bb >>= (b.bc & 7u); b.bc -= (b.bc & 7u);
            len = getb(&b, 16); nlen = getb(&b, 16);
            if ((len ^ 0xffffu) != nlen) { rc = UP_E_FORMAT; break; }
            /* the bit buffer may still hold whole bytes */
            while (len && b.bc >= 8u) { if (o >= outcap) { rc = UP_E_FORMAT; goto done; } out[o++] = (uint8_t)getb(&b, 8); --len; }
            if ((uint32_t)(b.end - b.p) < len || outcap - o < len) { rc = UP_E_FORMAT; break; }
            up_memcpy(out + o, b.p, len); b.p += len; o += len;
        } else if (type == 1 || type == 2) {
            if (type == 1) {
                unsigned i;
                for (i = 0; i < 144u; ++i) st->lens[i] = 8;
                for (; i < 256u; ++i) st->lens[i] = 9;
                for (; i < 280u; ++i) st->lens[i] = 7;
                for (; i < 288u; ++i) st->lens[i] = 8;
                build(&st->lit, st->lens, 288);
                for (i = 0; i < 30u; ++i) st->lens[i] = 5;
                build(&st->dist, st->lens, 30);
            } else {
                unsigned hlit = getb(&b, 5) + 257u, hdist = getb(&b, 5) + 1u, hclen = getb(&b, 4) + 4u, i;
                uint8_t cl[19];
                for (i = 0; i < 19u; ++i) cl[i] = 0;
                for (i = 0; i < hclen; ++i) cl[clorder[i]] = (uint8_t)getb(&b, 3);
                if (build(&st->lit, cl, 19) != 0) { rc = UP_E_FORMAT; break; }
                for (i = 0; i < hlit + hdist;) {
                    int s = decode(&b, &st->lit); unsigned rep, val = 0;
                    if (s < 0) { rc = UP_E_FORMAT; goto done; }
                    if (s < 16) { st->lens[i++] = (uint8_t)s; continue; }
                    if (s == 16) { if (!i) { rc = UP_E_FORMAT; goto done; } val = st->lens[i - 1]; rep = 3u + getb(&b, 2); }
                    else if (s == 17) rep = 3u + getb(&b, 3);
                    else rep = 11u + getb(&b, 7);
                    if (i + rep > hlit + hdist) { rc = UP_E_FORMAT; goto done; }
                    while (rep--) st->lens[i++] = (uint8_t)val;
                }
                if (build(&st->lit, st->lens, hlit) < 0) { rc = UP_E_FORMAT; break; }
                if (build(&st->dist, st->lens + hlit, hdist) < 0) { rc = UP_E_FORMAT; break; }
            }
            for (;;) {
                int s = decode(&b, &st->lit);
                if (s < 0) { rc = UP_E_FORMAT; goto done; }
                if (s < 256) { if (o >= outcap) { rc = UP_E_FORMAT; goto done; } out[o++] = (uint8_t)s; continue; }
                if (s == 256) break;
                s -= 257;
                if (s >= 29) { rc = UP_E_FORMAT; goto done; }
                {
                    uint32_t len = lbase[s] + getb(&b, lext[s]), dist; int d = decode(&b, &st->dist);
                    if (d < 0 || d >= 30) { rc = UP_E_FORMAT; goto done; }
                    dist = dbase[d] + getb(&b, dext[d]);
                    if (dist > o || outcap - o < len) { rc = UP_E_FORMAT; goto done; }
                    {
                        uint8_t *q = out + o, *r = q - dist;
                        o += len;
                        while (len--) *q++ = *r++;
                    }
                }
                if ((o & 0xffffu) < 300u) up_poll();
            }
        } else { rc = UP_E_FORMAT; break; }
        if (b.over > 4) { rc = UP_E_FORMAT; break; }
    } while (!last);
done:
    if (used) *used = (uint32_t)(b.p - in) - (b.bc >> 3);
    up_free(st);
    return rc < 0 ? rc : (int32_t)o;
}
