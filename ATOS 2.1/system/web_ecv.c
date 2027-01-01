/* web_ecv.c - fast ECDSA verification for WebATOS: P-256 and P-384 (1.1.2027).
 *
 * BearSSL's curve code is constant-time, which secret keys need.  Checking a
 * signature uses only public data, so here it may run in variable time:
 *   - interleaved wNAF ("Shamir's trick"): one chain of doublings for u1*G + u2*Q,
 *     w = 7 with a precomputed affine table for G, w = 5 for Q;
 *   - Montgomery field arithmetic in 32-bit words; both primes are -1 mod 2^32
 *     and their words are 0, 1 or 0xFFFFFFFF, so the reduction needs no
 *     multiplications (only the n*n product does: MULU.L 32x32->64);
 *   - Jacobian coordinates, a = -3 doubling (3M+5S), mixed addition for G.
 * P-384 is where it matters: BearSSL's generic P-384 took ~11 s per signature
 * on a 32 MHz 68030; certificate chains (Let's Encrypt E*, SSL.com, DigiCert G3)
 * are full of P-384 signatures.
 * wecv_impl() wraps a BearSSL br_ec_impl: muladd() for P-256/P-384 comes from
 * here, everything else (ECDHE: mul, mulgen) stays BearSSL's constant-time code.
 * Built twice: -m68030 (hardware 32x32->64 MULU.L, 68020-68040) and, with
 * -DECV_NO_MUL64, for the 68060, which lacks it: there a 32x32->64 product is
 * four 16x16 products (MULU.L 32x32->32 takes 2 cycles on a 68060). */
#include <stdint.h>
#include <stddef.h>
#include "bearssl.h"
#include "web_ecv.h"
#include "web_ecv_tab.inc"
/* arrays hold NMAX words, only N are used: GCC cannot see that the rest is never read */
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"

#ifdef ECV_NO_MUL64
#define wecv_impl wecv_impl60
#define ecv_p256 ecv_p256_60
#define ecv_row_kind ecv_row_kind60
static inline uint64_t mul64(uint32_t a, uint32_t b)
{
    uint32_t al = a & 0xffffu, ah = a >> 16, bl = b & 0xffffu, bh = b >> 16;
    uint64_t mid = (uint64_t)(al * bh) + (ah * bl);
    return ((uint64_t)(ah * bh) << 32) + (mid << 16) + (al * bl);
}
#define ECV_P256_DEFAULT 1        /* BearSSL's 15-bit P-256 is slow: use this one */
#else
#define mul64(a, b) ((uint64_t)(a) * (b))
#define ECV_P256_DEFAULT 1        /* on a 68030 under Hatari BearSSL's m31 P-256 took 2.8 s, this ~1 s */
#endif
/* t[0..n-1] += ai * b[0..n-1]; returns the carry word */
static uint32_t row_c(uint32_t *t, uint32_t ai, const uint32_t *b, unsigned n)
{
    uint64_t c = 0; unsigned j;
    for (j = 0; j < n; ++j) { c += mul64(ai, b[j]) + t[j]; t[j] = (uint32_t)c; c >>= 32; }
    return (uint32_t)c;
}
#if defined(__m68k__) && !defined(ECV_NO_MUL64)
/* 68030 assembler (z: a zero register of its own - an input 0 could share c's register);
   which register of "mulu.l <ea>,Da:Db" gets the high word
   is checked at start-up against row_c (row_ok), both orders are here */
#define ROW_ASM(name, PAIR)                                                          \
static uint32_t name(uint32_t *t, uint32_t ai, const uint32_t *b, unsigned n)       \
{                                                                                    \
    uint32_t c = 0, lo, hi, z; unsigned k = n - 1;                                   \
    __asm__ volatile(                                                                \
        "moveq #0,%[z]\n"                                                            \
        "1:\tmove.l (%[b])+,%[lo]\n\t"                                             \
        "mulu.l %[ai]," PAIR "\n\t"                                                 \
        "add.l %[c],%[lo]\n\t"                                                      \
        "addx.l %[z],%[hi]\n\t"                                                     \
        "add.l (%[t]),%[lo]\n\t"                                                    \
        "addx.l %[z],%[hi]\n\t"                                                     \
        "move.l %[lo],(%[t])+\n\t"                                                  \
        "move.l %[hi],%[c]\n\t"                                                     \
        "dbra %[k],1b"                                                               \
        : [t] "+&a" (t), [b] "+&a" (b), [k] "+&d" (k), [c] "+&d" (c), [lo] "=&d" (lo), [hi] "=&d" (hi), [z] "=&d" (z) \
        : [ai] "d" (ai)                                                              \
        : "cc", "memory");                                                           \
    return c;                                                                        \
}
ROW_ASM(row_a, "%[hi]:%[lo]")
ROW_ASM(row_b, "%[lo]:%[hi]")
#endif
static uint32_t (*mac_row)(uint32_t *, uint32_t, const uint32_t *, unsigned) = row_c;
int ecv_row_kind;                  /* diagnostics: 0 C, 1/2 assembler variant */
static int row_ok(uint32_t (*f)(uint32_t *, uint32_t, const uint32_t *, unsigned))
{
    static const uint32_t b[5] = { 0xffffffffu, 0x80000001u, 0x12345678u, 0xfedcba98u, 7u };
    uint32_t t1[5] = { 0xffffffffu, 1u, 0x9abcdef0u, 0u, 0xffffffffu }, t2[5];
    unsigned i; uint32_t c1, c2;
    for (i = 0; i < 5u; ++i) t2[i] = t1[i];
    c1 = row_c(t1, 0xfffffffdu, b, 5); c2 = f(t2, 0xfffffffdu, b, 5);
    if (c1 != c2) return 0;
    for (i = 0; i < 5u; ++i) if (t1[i] != t2[i]) return 0;
    return 1;
}
static void pick_row(void)
{
#if defined(__m68k__) && !defined(ECV_NO_MUL64)
    if (row_ok(row_a)) { mac_row = row_a; ecv_row_kind = 1; return; }
    if (row_ok(row_b)) { mac_row = row_b; ecv_row_kind = 2; return; }
#endif
    (void)row_ok; mac_row = row_c; ecv_row_kind = 0;
}
#define NMAX 12
typedef uint32_t fe[NMAX];
typedef struct { fe x, y, z; int inf; } jpt;

typedef struct {
    unsigned n;                    /* words */
    const uint32_t *p, *bm, *r2, *onem, *g;
    uint8_t kind[NMAX];            /* p's words: 0 = 0, 1 = 0xFFFFFFFF, 2 = 1, 3 = other */
} curve_t;
static curve_t C256, C384;
static const curve_t *cv;
static unsigned N;

static void setup(curve_t *c, unsigned n, const uint32_t *p, const uint32_t *bm, const uint32_t *r2,
                  const uint32_t *onem, const uint32_t *g)
{
    unsigned i;
    c->n = n; c->p = p; c->bm = bm; c->r2 = r2; c->onem = onem; c->g = g;
    for (i = 0; i < n; ++i) c->kind[i] = p[i] == 0 ? 0 : p[i] == 0xffffffffu ? 1 : p[i] == 1u ? 2 : 3;
}

/* --- field ------------------------------------------------------------------------ */
static int ge_p(const uint32_t *a)              /* a >= p */
{
    unsigned i = N;
    while (i--) { if (a[i] != cv->p[i]) return a[i] > cv->p[i]; }
    return 1;
}
static void sub_p(uint32_t *a)
{
    unsigned i; uint32_t br = 0;
    for (i = 0; i < N; ++i) { uint32_t pi = cv->p[i], t = a[i] - pi - br; br = (a[i] < pi) | ((a[i] == pi) & br); a[i] = t; }
}
static void fe_add(uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    unsigned i; uint32_t c = 0;
    for (i = 0; i < N; ++i) { uint32_t s = a[i] + c; c = s < c; r[i] = s + b[i]; c += r[i] < s; }
    if (c || ge_p(r)) sub_p(r);
}
static void fe_sub(uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    unsigned i; uint32_t br = 0;
    for (i = 0; i < N; ++i) { uint32_t t = a[i] - b[i] - br; br = (a[i] < b[i]) | ((a[i] == b[i]) & br); r[i] = t; }
    if (br) { uint32_t c = 0;
        for (i = 0; i < N; ++i) { uint32_t s = r[i] + c; c = s < c; r[i] = s + cv->p[i]; c += r[i] < s; } }
}
static int fe_zero(const uint32_t *a) { unsigned i; uint32_t o = 0; for (i = 0; i < N; ++i) o |= a[i]; return !o; }
static void fe_copy(uint32_t *r, const uint32_t *a) { unsigned i; for (i = 0; i < N; ++i) r[i] = a[i]; }
static int fe_eq(const uint32_t *a, const uint32_t *b) { unsigned i; for (i = 0; i < N; ++i) if (a[i] != b[i]) return 0; return 1; }

/* t[0..2n+1] (a product) -> r = t/R mod p */
static void mont_reduce(uint32_t *r, uint32_t *t)
{
    unsigned i, j, n = N;
    for (i = 0; i < n; ++i) {                    /* Montgomery: -p^-1 = 1 mod 2^32, m = t[i] */
        uint32_t m = t[i]; uint64_t c = 0; unsigned k;
        if (!m) continue;
        for (j = 0; j < n; ++j) {
            uint64_t mp;
            switch (cv->kind[j]) {
            case 0: mp = 0; break;
            case 1: mp = ((uint64_t)m << 32) - m; break;
            case 2: mp = m; break;
            default: mp = mul64(m, cv->p[j]); break;
            }
            c += mp + t[i + j];
            t[i + j] = (uint32_t)c; c >>= 32;
        }
        for (k = i + n; c && k < 2 * n + 2; ++k) { c += t[k]; t[k] = (uint32_t)c; c >>= 32; }
    }
    for (i = 0; i < n; ++i) r[i] = t[n + i];
    if (t[2 * n] || ge_p(r)) sub_p(r);
}
/* r = a*b/R mod p */
static void fe_mul(uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    uint32_t t[2 * NMAX + 2];
    unsigned i, n = N;
    for (i = 0; i < 2 * n + 2; ++i) t[i] = 0;
    for (i = 0; i < n; ++i) if (a[i]) t[i + n] = mac_row(t + i, a[i], b, n);     /* product */
    mont_reduce(r, t);
}
/* r = a*a/R mod p: cross products once, doubled, then the squares (n(n+1)/2 products) */
static void fe_sqr(uint32_t *r, const uint32_t *a)
{
    uint32_t t[2 * NMAX + 2];
    unsigned i, n = N;
    uint32_t top;
    for (i = 0; i < 2 * n + 2; ++i) t[i] = 0;
    for (i = 0; i + 1 < n; ++i) if (a[i]) t[i + n] = mac_row(t + 2 * i + 1, a[i], a + i + 1, n - i - 1);
    top = 0;                                     /* double */
    for (i = 0; i < 2 * n; ++i) { uint32_t v = t[i]; t[i] = (v << 1) | top; top = v >> 31; }
    {   uint64_t c = 0;                          /* + a[i]^2 */
        for (i = 0; i < n; ++i) {
            uint64_t sq = mul64(a[i], a[i]);
            c += (uint64_t)t[2 * i] + (uint32_t)sq; t[2 * i] = (uint32_t)c; c >>= 32;
            c += (uint64_t)t[2 * i + 1] + (uint32_t)(sq >> 32); t[2 * i + 1] = (uint32_t)c; c >>= 32;
        }
        t[2 * n] += (uint32_t)c;
    }
    mont_reduce(r, t);
}

/* a^(p-2): 4-bit windows */
static void fe_inv(uint32_t *r, const uint32_t *a)
{
    fe tab[16], acc, e; unsigned i, k, started = 0;
    fe_copy(tab[0], cv->onem); fe_copy(tab[1], a);
    for (i = 2; i < 16; ++i) fe_mul(tab[i], tab[i - 1], a);
    fe_copy(e, cv->p); e[0] -= 2;                /* p - 2 (p ends in ...FFFF) */
    fe_copy(acc, cv->onem);
    for (i = N * 8; i--;) {
        unsigned nib = (e[i >> 3] >> ((i & 7u) * 4)) & 15u;
        if (started) for (k = 0; k < 4; ++k) fe_sqr(acc, acc);
        if (nib) { if (started) fe_mul(acc, acc, tab[nib]); else fe_copy(acc, tab[nib]); started = 1; }
    }
    fe_copy(r, acc);
}

/* --- points (Jacobian, a = -3) ------------------------------------------------------ */
static void pt_dbl(jpt *r, const jpt *p)
{
    fe d, g, be, al, t, u;
    if (p->inf || fe_zero(p->y)) { r->inf = 1; return; }
    fe_sqr(d, p->z);                             /* delta */
    fe_sqr(g, p->y);                             /* gamma */
    fe_mul(be, p->x, g);                         /* beta */
    fe_sub(t, p->x, d); fe_add(u, p->x, d); fe_mul(al, t, u);
    fe_add(t, al, al); fe_add(al, al, t);        /* alpha = 3(x-d)(x+d) */
    fe_add(t, p->y, p->z); fe_sqr(t, t); fe_sub(t, t, g); fe_sub(r->z, t, d);
    fe_sqr(t, al); fe_add(u, be, be); fe_add(u, u, u); fe_add(be, u, u);    /* u = 4b, be = 8b */
    fe_sub(r->x, t, be);
    fe_sub(u, u, r->x); fe_mul(u, al, u);
    fe_sqr(g, g); fe_add(g, g, g); fe_add(g, g, g); fe_add(g, g, g);       /* 8 gamma^2 */
    fe_sub(r->y, u, g);
    r->inf = 0;
}
/* r = p + (x2, y2, z2); z2 == 0 pointer means affine (z = 1) */
static void pt_add(jpt *r, const jpt *p, const uint32_t *x2, const uint32_t *y2, const uint32_t *z2)
{
    fe z1z1, u1, u2, s1, s2, h, rr, i, j, v, t;
    if (p->inf) {
        fe_copy(r->x, x2); fe_copy(r->y, y2);
        if (z2) fe_copy(r->z, z2); else fe_copy(r->z, cv->onem);
        r->inf = 0; return;
    }
    fe_sqr(z1z1, p->z);
    if (z2) { fe z2z2; fe_sqr(z2z2, z2); fe_mul(u1, p->x, z2z2); fe_mul(s1, z2, z2z2); fe_mul(s1, p->y, s1); }
    else { fe_copy(u1, p->x); fe_copy(s1, p->y); }       /* affine second point: U1 = X1, S1 = Y1 */
    fe_mul(u2, x2, z1z1);
    fe_mul(s2, p->z, z1z1); fe_mul(s2, y2, s2);
    fe_sub(h, u2, u1); fe_sub(rr, s2, s1);
    if (fe_zero(h)) {
        if (fe_zero(rr)) { jpt q = *p; pt_dbl(r, &q); } else r->inf = 1;
        return;
    }
    fe_add(rr, rr, rr);                          /* r = 2(s2 - s1) */
    fe_add(i, h, h); fe_sqr(i, i);               /* I = (2h)^2 */
    fe_mul(j, h, i);
    fe_mul(v, u1, i);
    {   fe zs;                                    /* z3 = ((z1+z2)^2 - z1z1 - z2z2) h, or 2 z1 h */
        if (z2) { fe z2z2; fe_sqr(z2z2, z2); fe_add(zs, p->z, z2); fe_sqr(zs, zs); fe_sub(zs, zs, z1z1); fe_sub(zs, zs, z2z2); }
        else fe_add(zs, p->z, p->z);
        fe_mul(r->z, zs, h); }
    fe_sqr(t, rr); fe_sub(t, t, j); fe_sub(t, t, v); fe_sub(r->x, t, v);
    fe_sub(t, v, r->x); fe_mul(t, rr, t);
    fe_mul(s1, s1, j); fe_add(s1, s1, s1);
    fe_sub(r->y, t, s1);
    r->inf = 0;
}

/* --- scalars ----------------------------------------------------------------------- */
/* width-w NAF of a big-endian number; returns the length */
static unsigned wnaf(int8_t *d, const unsigned char *x, size_t xlen, unsigned w)
{
    uint32_t k[NMAX + 2]; unsigned i, nw = (unsigned)((xlen + 3) / 4) + 1, len = 0;
    int32_t half = 1 << (w - 1), full = 1 << w;
    for (i = 0; i < NMAX + 2; ++i) k[i] = 0;
    for (i = 0; i < xlen; ++i) { unsigned b = (unsigned)(xlen - 1 - i); k[b >> 2] |= (uint32_t)x[i] << ((b & 3u) * 8); }
    for (;;) {
        int z = 1; for (i = 0; i < nw; ++i) if (k[i]) { z = 0; break; }
        if (z) break;
        if (k[0] & 1u) {
            int32_t m = (int32_t)(k[0] & (uint32_t)(full - 1));
            if (m >= half) m -= full;
            d[len] = (int8_t)m;
            if (m > 0) { uint32_t s = (uint32_t)m; for (i = 0; i < nw; ++i) { uint32_t t = k[i]; k[i] = t - s; s = t < s; if (!s) break; } }
            else { uint32_t s = (uint32_t)-m; for (i = 0; i < nw; ++i) { uint32_t t = k[i] + s; s = t < s; k[i] = t; if (!s) break; } }
        } else d[len] = 0;
        ++len;
        for (i = 0; i < nw; ++i) k[i] = (k[i] >> 1) | (i + 1 < nw ? k[i + 1] << 31 : 0);
    }
    return len;
}

static void from_bytes(uint32_t *r, const unsigned char *b)    /* N*4 big-endian bytes */
{
    unsigned i;
    for (i = 0; i < N; ++i) { const unsigned char *q = b + (N - 1 - i) * 4; r[i] = (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3]; }
}
static void to_bytes(unsigned char *b, const uint32_t *a)
{
    unsigned i;
    for (i = 0; i < N; ++i) { unsigned char *q = b + (N - 1 - i) * 4; q[0] = (unsigned char)(a[i] >> 24); q[1] = (unsigned char)(a[i] >> 16); q[2] = (unsigned char)(a[i] >> 8); q[3] = (unsigned char)a[i]; }
}
/* decode 04|X|Y, check it is on the curve; Montgomery form */
static int decode(uint32_t *x, uint32_t *y, const unsigned char *b, size_t len)
{
    fe t, u, v;
    if (len != 1 + 8 * N || b[0] != 4) return 0;
    from_bytes(x, b + 1); from_bytes(y, b + 1 + 4 * N);
    if (ge_p(x) || ge_p(y)) return 0;
    fe_mul(x, x, cv->r2); fe_mul(y, y, cv->r2);
    fe_sqr(t, y);                                /* y^2 == x^3 - 3x + b */
    fe_sqr(u, x); fe_mul(u, u, x);
    fe_add(v, x, x); fe_add(v, v, x); fe_sub(u, u, v); fe_add(u, u, cv->bm);
    return fe_eq(t, u);
}

static const br_ec_impl *inner;
int ecv_p256 = ECV_P256_DEFAULT;            /* 1: P-256 here too */
static br_ec_impl outer;
static uint32_t ecv_muladd(unsigned char *A, const unsigned char *B, size_t len,
                           const unsigned char *x, size_t xlen, const unsigned char *y, size_t ylen, int curve)
{
    static int8_t dq[400], dg[400];
    jpt qt[8], q2, r; fe ax, ay, bx = { 0 }, by = { 0 };
    unsigned lq, lg, i, top;
    if (curve == BR_EC_secp256r1 && ecv_p256) cv = &C256; else if (curve == BR_EC_secp384r1) cv = &C384;
    else return inner->muladd(A, B, len, x, xlen, y, ylen, curve);
    N = cv->n;
    if (xlen > 4u * N || ylen > 4u * N) return 0;
    if (!decode(ax, ay, A, len)) return 0;
    if (B && !decode(bx, by, B, len)) return 0;
    /* A table: odd multiples 1..15 (Jacobian) */
    fe_copy(qt[0].x, ax); fe_copy(qt[0].y, ay); fe_copy(qt[0].z, cv->onem); qt[0].inf = 0;
    pt_dbl(&q2, &qt[0]);
    for (i = 1; i < 8u; ++i) { if (q2.inf) pt_add(&qt[i], &qt[i - 1], ax, ay, 0); else pt_add(&qt[i], &qt[i - 1], q2.x, q2.y, q2.z); }
    lq = wnaf(dq, x, xlen, 5);
    lg = wnaf(dg, y, ylen, B ? 5 : 7);
    if (B) {   /* second explicit point: same treatment as A (rare; BearSSL ECDSA passes NULL) */
        jpt bt[8], b2;
        fe_copy(bt[0].x, bx); fe_copy(bt[0].y, by); fe_copy(bt[0].z, cv->onem); bt[0].inf = 0;
        pt_dbl(&b2, &bt[0]);
        for (i = 1; i < 8u; ++i) { if (b2.inf) pt_add(&bt[i], &bt[i - 1], bx, by, 0); else pt_add(&bt[i], &bt[i - 1], b2.x, b2.y, b2.z); }
        r.inf = 1; top = lq > lg ? lq : lg;
        for (i = top; i--;) {
            fe ny;
            pt_dbl(&r, &r);
            if (i < lq && dq[i]) { const jpt *e = &qt[(dq[i] < 0 ? -dq[i] : dq[i]) >> 1];
                if (dq[i] < 0) { fe z0 = { 0 }; fe_sub(ny, z0, e->y); pt_add(&r, &r, e->x, ny, e->z); } else pt_add(&r, &r, e->x, e->y, e->z); }
            if (i < lg && dg[i]) { const jpt *e = &bt[(dg[i] < 0 ? -dg[i] : dg[i]) >> 1];
                if (dg[i] < 0) { fe z0 = { 0 }; fe_sub(ny, z0, e->y); pt_add(&r, &r, e->x, ny, e->z); } else pt_add(&r, &r, e->x, e->y, e->z); }
        }
    } else {
        r.inf = 1; top = lq > lg ? lq : lg;
        for (i = top; i--;) {
            fe ny, z0 = { 0 };
            if (!r.inf) pt_dbl(&r, &r);
            if (i < lq && dq[i]) { const jpt *e = &qt[(dq[i] < 0 ? -dq[i] : dq[i]) >> 1];
                if (dq[i] < 0) { fe_sub(ny, z0, e->y); pt_add(&r, &r, e->x, ny, e->z); } else pt_add(&r, &r, e->x, e->y, e->z); }
            if (i < lg && dg[i]) { const uint32_t *gx = cv->g + (unsigned)((dg[i] < 0 ? -dg[i] : dg[i]) >> 1) * 2u * N, *gy = gx + N;
                if (dg[i] < 0) { fe_sub(ny, z0, gy); pt_add(&r, &r, gx, ny, 0); } else pt_add(&r, &r, gx, gy, 0); }
        }
    }
    if (r.inf) return 0;
    {   fe zi, z2, one = { 0 };
        fe_inv(zi, r.z); fe_sqr(z2, zi);
        fe_mul(r.x, r.x, z2); fe_mul(z2, z2, zi); fe_mul(r.y, r.y, z2);
        one[0] = 1; fe_mul(r.x, r.x, one); fe_mul(r.y, r.y, one);
        A[0] = 4; to_bytes(A + 1, r.x); to_bytes(A + 1 + 4 * N, r.y); }
    return 1;
}

const br_ec_impl *wecv_impl(const br_ec_impl *base)
{
    setup(&C256, 8, p256_p, p256_bm, p256_r2, p256_onem, p256_g);
    setup(&C384, 12, p384_p, p384_bm, p384_r2, p384_onem, p384_g);
    pick_row();
    inner = base; outer = *base; outer.muladd = ecv_muladd;
    return &outer;
}
