/* mini_libc.c - the handful of C library functions dmc_unrar needs */
#include <stddef.h>
void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dp = d; const unsigned char *sp = s;
    if (!(((size_t)dp | (size_t)sp) & 3u)) {
        while (n >= 16u) {
            unsigned long *d4 = (unsigned long *)(void *)dp; const unsigned long *s4 = (const unsigned long *)(const void *)sp;
            d4[0] = s4[0]; d4[1] = s4[1]; d4[2] = s4[2]; d4[3] = s4[3]; dp += 16; sp += 16; n -= 16u;
        }
    }
    while (n--) *dp++ = *sp++;
    return d;
}
void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *dp = d; const unsigned char *sp = s;
    if (dp == sp || !n) return d;
    if (dp < sp || dp >= sp + n) return memcpy(d, s, n);
    dp += n; sp += n;
    while (n--) *--dp = *--sp;
    return d;
}
void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    if (n >= 16u) {
        unsigned long v = (unsigned char)c; v |= v << 8; v |= v << 16;
        while (n && ((size_t)p & 3u)) { *p++ = (unsigned char)c; --n; }
        while (n >= 16u) { unsigned long *q = (unsigned long *)(void *)p; q[0] = v; q[1] = v; q[2] = v; q[3] = v; p += 16; n -= 16u; }
    }
    while (n--) *p++ = (unsigned char)c;
    return d;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    for (; n; --n, ++x, ++y) if (*x != *y) return *x - *y;
    return 0;
}
void *memchr(const void *s, int c, size_t n)
{
    const unsigned char *p = s;
    for (; n; --n, ++p) if (*p == (unsigned char)c) return (void *)p;
    return 0;
}
size_t strlen(const char *s) { size_t k = 0; while (s[k]) ++k; return k; }
int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; --n, ++a, ++b) { if (*a != *b) return (unsigned char)*a - (unsigned char)*b; if (!*a) return 0; }
    return 0;
}
