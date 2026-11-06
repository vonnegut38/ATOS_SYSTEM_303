/* up_util.c - small helpers shared by the UNPACK decoders */
#include "up.h"

void up_memcpy(void *d, const void *s, uint32_t n)
{
    uint8_t *dp = (uint8_t *)d; const uint8_t *sp = (const uint8_t *)s;
    if (!(((uintptr_t)dp | (uintptr_t)sp) & 3u)) {
        while (n >= 16u) {
            uint32_t *d4 = (uint32_t *)(void *)dp; const uint32_t *s4 = (const uint32_t *)(const void *)sp;
            d4[0] = s4[0]; d4[1] = s4[1]; d4[2] = s4[2]; d4[3] = s4[3];
            dp += 16; sp += 16; n -= 16u;
        }
    }
    while (n--) *dp++ = *sp++;
}
void up_memset(void *d, int c, uint32_t n)
{
    uint8_t *p = (uint8_t *)d;
    while (n--) *p++ = (uint8_t)c;
}
uint32_t up_strlen(const char *s) { uint32_t k = 0; while (s[k]) ++k; return k; }

static uint32_t crc32_tab[256];
static uint16_t crc16_tab[256];
static uint8_t tabs_ready;
static void tabs(void)
{
    uint32_t i, k, c; uint16_t h;
    for (i = 0; i < 256u; ++i) {
        c = i; for (k = 0; k < 8u; ++k) c = (c & 1u) ? (c >> 1) ^ 0xedb88320u : c >> 1;
        crc32_tab[i] = c;
        h = (uint16_t)i; for (k = 0; k < 8u; ++k) h = (uint16_t)((h & 1u) ? (h >> 1) ^ 0xa001u : h >> 1);
        crc16_tab[i] = h;
    }
    tabs_ready = 1;
}
uint32_t up_crc32(uint32_t crc, const uint8_t *p, uint32_t n)
{
    if (!tabs_ready) tabs();
    {
    const uint32_t *t = crc32_tab;
    crc = ~crc;
    while (n >= 4u) {
        crc = t[(crc ^ p[0]) & 255u] ^ (crc >> 8);
        crc = t[(crc ^ p[1]) & 255u] ^ (crc >> 8);
        crc = t[(crc ^ p[2]) & 255u] ^ (crc >> 8);
        crc = t[(crc ^ p[3]) & 255u] ^ (crc >> 8);
        p += 4; n -= 4u;
    }
    while (n--) crc = t[(crc ^ *p++) & 255u] ^ (crc >> 8);
    return ~crc;
    }
}
uint16_t up_crc16(uint16_t crc, const uint8_t *p, uint32_t n)
{
    if (!tabs_ready) tabs();
    while (n--) crc = (uint16_t)(crc16_tab[(crc ^ *p++) & 255u] ^ (crc >> 8));
    return crc;
}
uint16_t up_le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t up_le32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
uint16_t up_be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
uint32_t up_be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

unsigned up_cleanpath(char *out, unsigned cap, const char *in, uint32_t len)
{
    unsigned o = 0; uint32_t i = 0;
    if (!cap) return 0;
    if (len >= 2u && in[1] == ':') i = 2;          /* drive letter */
    while (i < len && in[i]) {
        uint32_t s = i, e;
        unsigned char c;
        while (i < len && in[i] && in[i] != '/' && in[i] != '\\' && (unsigned char)in[i] != 0xffu) ++i;
        e = i;
        if (i < len && in[i]) ++i;                 /* separator */
        if (e == s) continue;                      /* empty component */
        if (e - s == 1u && in[s] == '.') continue;
        if (e - s == 2u && in[s] == '.' && in[s + 1] == '.') continue;
        if (o && o + 1u < cap) out[o++] = '/';
        for (; s < e && o + 1u < cap; ++s) {
            c = (unsigned char)in[s];
            out[o++] = (char)(c < 32u ? '_' : c);
        }
    }
    out[o] = 0;
    return o;
}
int up_has_ext(const char *name, const char *ext)
{
    const char *dot = 0; unsigned k;
    for (; *name; ++name) { if (*name == '.') dot = name + 1; else if (*name == '\\' || *name == '/') dot = 0; }
    if (!dot) return 0;
    for (k = 0; ext[k]; ++k) {
        char c = dot[k];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c != ext[k]) return 0;
    }
    return dot[k] == 0;
}
