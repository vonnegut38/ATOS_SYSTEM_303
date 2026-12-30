/* smb_crypto.c - MD4, MD5, HMAC-MD5, SHA-256, HMAC-SHA256 for the SMB2 client
 * (NTLMv2 logon and SMB 2.x message signing).  Plain C, no tables of pointers,
 * no 64-bit arithmetic: usable inside a position-independent ATOS module and
 * on the host for the unit test (tests/test_smb_crypto.c). */
#include <stdint.h>
#include "smb_crypto.h"

static uint32_t rol(uint32_t x, unsigned n) { return (x << n) | (x >> (32u - n)); }
static uint32_t ror(uint32_t x, unsigned n) { return (x >> n) | (x << (32u - n)); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put_be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

/* --- MD4 / MD5 share the padding ------------------------------------------------ */
static void md4_block(uint32_t *h, const uint8_t *b)
{
    uint32_t x[16], a = h[0], bb = h[1], c = h[2], d = h[3];
    unsigned i;
    static const uint8_t r1[4] = {3, 7, 11, 19}, r2[4] = {3, 5, 9, 13}, r3[4] = {3, 9, 11, 15};
    static const uint8_t o3[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
    for (i = 0; i < 16u; ++i) x[i] = le32(b + 4 * i);
    for (i = 0; i < 16u; ++i) {
        uint32_t f = (bb & c) | (~bb & d), t = rol(a + f + x[i], r1[i & 3]);
        a = d; d = c; c = bb; bb = t;
    }
    for (i = 0; i < 16u; ++i) {
        unsigned k = (i & 3) * 4 + (i >> 2);
        uint32_t g = (bb & c) | (bb & d) | (c & d), t = rol(a + g + x[k] + 0x5a827999u, r2[i & 3]);
        a = d; d = c; c = bb; bb = t;
    }
    for (i = 0; i < 16u; ++i) {
        uint32_t hh = bb ^ c ^ d, t = rol(a + hh + x[o3[i]] + 0x6ed9eba1u, r3[i & 3]);
        a = d; d = c; c = bb; bb = t;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d;
}
static void md5_block(uint32_t *h, const uint8_t *b)
{
    static const uint32_t K[64] = {
        0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
        0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
        0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
        0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
        0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
        0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
        0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
        0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391 };
    static const uint8_t R[16] = {7,12,17,22, 5,9,14,20, 4,11,16,23, 6,10,15,21};
    uint32_t x[16], a = h[0], bb = h[1], c = h[2], d = h[3];
    unsigned i;
    for (i = 0; i < 16u; ++i) x[i] = le32(b + 4 * i);
    for (i = 0; i < 64u; ++i) {
        uint32_t f; unsigned g, t = i >> 4;
        if (t == 0) { f = (bb & c) | (~bb & d); g = i; }
        else if (t == 1) { f = (d & bb) | (~d & c); g = (5 * i + 1) & 15; }
        else if (t == 2) { f = bb ^ c ^ d; g = (3 * i + 5) & 15; }
        else { f = c ^ (bb | ~d); g = (7 * i) & 15; }
        f = f + a + K[i] + x[g];
        a = d; d = c; c = bb; bb = bb + rol(f, R[t * 4 + (i & 3)]);
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d;
}
static void md_hash(int md5, const uint8_t *m, uint32_t n, uint8_t out[16])
{
    uint32_t h[4], i, left = n;
    uint8_t blk[64];
    h[0] = 0x67452301u; h[1] = 0xefcdab89u; h[2] = 0x98badcfeu; h[3] = 0x10325476u;
    while (left >= 64u) { if (md5) md5_block(h, m); else md4_block(h, m); m += 64; left -= 64; }
    for (i = 0; i < 64u; ++i) blk[i] = 0;
    for (i = 0; i < left; ++i) blk[i] = m[i];
    blk[left] = 0x80;
    if (left >= 56u) { if (md5) md5_block(h, blk); else md4_block(h, blk); for (i = 0; i < 64u; ++i) blk[i] = 0; }
    put_le32(blk + 56, n << 3); put_le32(blk + 60, n >> 29);
    if (md5) md5_block(h, blk); else md4_block(h, blk);
    for (i = 0; i < 4u; ++i) put_le32(out + 4 * i, h[i]);
}
void smb_md4(const uint8_t *m, uint32_t n, uint8_t out[16]) { md_hash(0, m, n, out); }
void smb_md5(const uint8_t *m, uint32_t n, uint8_t out[16]) { md_hash(1, m, n, out); }

/* --- SHA-256 ------------------------------------------------------------------- */
static void sha_block(uint32_t *h, const uint8_t *b)
{
    static const uint32_t K[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
    uint32_t w[64], a, bb, c, d, e, f, g, hh;
    unsigned i;
    for (i = 0; i < 16u; ++i) w[i] = be32(b + 4 * i);
    for (; i < 64u; ++i) {
        uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h[0]; bb = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; hh = h[7];
    for (i = 0; i < 64u; ++i) {
        uint32_t S1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25), ch = (e & f) ^ (~e & g);
        uint32_t t1 = hh + S1 + ch + K[i] + w[i];
        uint32_t S0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22), mj = (a & bb) ^ (a & c) ^ (bb & c);
        uint32_t t2 = S0 + mj;
        hh = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}
void smb_sha256_init(smb_sha256_t *s)
{
    s->h[0] = 0x6a09e667u; s->h[1] = 0xbb67ae85u; s->h[2] = 0x3c6ef372u; s->h[3] = 0xa54ff53au;
    s->h[4] = 0x510e527fu; s->h[5] = 0x9b05688cu; s->h[6] = 0x1f83d9abu; s->h[7] = 0x5be0cd19u;
    s->len = 0; s->fill = 0;
}
void smb_sha256_add(smb_sha256_t *s, const uint8_t *m, uint32_t n)
{
    s->len += n;
    while (n) {
        uint32_t take = 64u - s->fill;
        if (take > n) take = n;
        { uint32_t i; for (i = 0; i < take; ++i) s->buf[s->fill + i] = m[i]; }
        s->fill += take; m += take; n -= take;
        if (s->fill == 64u) { sha_block(s->h, s->buf); s->fill = 0; }
    }
}
void smb_sha256_done(smb_sha256_t *s, uint8_t out[32])
{
    uint32_t i, bits_lo = s->len << 3, bits_hi = s->len >> 29;
    s->buf[s->fill++] = 0x80;
    if (s->fill > 56u) { while (s->fill < 64u) s->buf[s->fill++] = 0; sha_block(s->h, s->buf); s->fill = 0; }
    while (s->fill < 56u) s->buf[s->fill++] = 0;
    put_be32(s->buf + 56, bits_hi); put_be32(s->buf + 60, bits_lo);
    sha_block(s->h, s->buf);
    for (i = 0; i < 8u; ++i) put_be32(out + 4 * i, s->h[i]);
}

/* --- HMAC ------------------------------------------------------------------------ */
void smb_hmac_md5(const uint8_t *key, uint32_t klen, const uint8_t *m1, uint32_t n1,
                  const uint8_t *m2, uint32_t n2, uint8_t out[16])
{
    /* the messages here are short (<= 1 KB total): one stack buffer */
    static uint8_t buf[64 + 1100];          /* static: the kernel stack is small */
    uint8_t k[64], inner[16];
    uint32_t i;
    if (klen > 64u) { smb_md5(key, klen, k); klen = 16; key = k; }
    for (i = 0; i < 64u; ++i) buf[i] = (uint8_t)((i < klen ? key[i] : 0) ^ 0x36);
    if (n1 + n2 > 1100u) { for (i = 0; i < 16u; ++i) out[i] = 0; return; }
    for (i = 0; i < n1; ++i) buf[64 + i] = m1[i];
    for (i = 0; i < n2; ++i) buf[64 + n1 + i] = m2[i];
    smb_md5(buf, 64u + n1 + n2, inner);
    for (i = 0; i < 64u; ++i) buf[i] = (uint8_t)((i < klen ? key[i] : 0) ^ 0x5c);
    for (i = 0; i < 16u; ++i) buf[64 + i] = inner[i];
    smb_md5(buf, 80u, out);
}
void smb_hmac_sha256(const uint8_t key[16], const uint8_t *m, uint32_t n, uint8_t out[32])
{
    smb_sha256_t s;
    uint8_t pad[64], inner[32];
    uint32_t i;
    for (i = 0; i < 64u; ++i) pad[i] = (uint8_t)((i < 16u ? key[i] : 0) ^ 0x36);
    smb_sha256_init(&s); smb_sha256_add(&s, pad, 64); smb_sha256_add(&s, m, n); smb_sha256_done(&s, inner);
    for (i = 0; i < 64u; ++i) pad[i] = (uint8_t)((i < 16u ? key[i] : 0) ^ 0x5c);
    smb_sha256_init(&s); smb_sha256_add(&s, pad, 64); smb_sha256_add(&s, inner, 32); smb_sha256_done(&s, out);
}

/* --- RC4 (NTLM key exchange: 16-byte session key) ----------------------------- */
void smb_rc4(const uint8_t *key, uint32_t klen, const uint8_t *in, uint8_t *out, uint32_t n)
{
    static uint8_t S[256];
    uint32_t i, j = 0, k;
    uint8_t t;
    for (i = 0; i < 256u; ++i) S[i] = (uint8_t)i;
    for (i = 0; i < 256u; ++i) { j = (j + S[i] + key[i % klen]) & 255u; t = S[i]; S[i] = S[j]; S[j] = t; }
    i = j = 0;
    for (k = 0; k < n; ++k) {
        i = (i + 1u) & 255u; j = (j + S[i]) & 255u;
        t = S[i]; S[i] = S[j]; S[j] = t;
        out[k] = in[k] ^ S[(S[i] + S[j]) & 255u];
    }
}
