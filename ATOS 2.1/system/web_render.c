/* web_render.c - fonts and drawing for WEB.APP (31.12.2026).  See web.h. */
#include "web.h"
#include "web_fonts.inc"

const uint16_t web_palette[20] = {
    0x00c, 0x60a, 0xddd, 0xbbb, 0x666, 0xccc, 0x555, 0xc00, 0x070,
    0x008, 0x9bf, 0xdef, 0xffc, 0xf80, 0x088, 0x800, 0x880,
    0xeee, 0x999, 0x808
};

/* logical colour -> palette entry actually used (WebATOS maps its colours
   onto the palette in use; identity until web_map_set) */
static uint8_t cmap[256]; static int cmap_ready;
static void cmap_init(void) { unsigned i; for (i = 0; i < 256u; ++i) cmap[i] = (uint8_t)i; cmap_ready = 1; }
void web_map_set(uint8_t logical, uint8_t real) { if (!cmap_ready) cmap_init(); cmap[logical] = real; }
uint8_t web_map_get(uint8_t logical) { return cmap_ready ? cmap[logical] : logical; }
#define MAPC(c) (cmap_ready ? cmap[c] : (c))

typedef struct {
    const uint8_t *adv, *w, *bits; const int8_t *xo; const uint32_t *off; int h, asc;
} font_t;
static font_t fonts[WF_COUNT];
static int fonts_ready;
static void fonts_init(void)
{
#define F(i, n, N) fonts[i].adv = wf_##n##_adv; fonts[i].w = wf_##n##_w; fonts[i].bits = wf_##n##_bits; \
    fonts[i].xo = wf_##n##_xo; fonts[i].off = wf_##n##_off; fonts[i].h = WF_##N##_H; fonts[i].asc = WF_##N##_ASC;
    F(WF_NORMAL, normal, NORMAL) F(WF_BOLD, bold, BOLD) F(WF_ITALIC, italic, ITALIC) F(WF_H1, h1, H1)
    F(WF_H2, h2, H2) F(WF_MONO, mono, MONO) F(WF_SMALL, small, SMALL)
#undef F
    fonts_ready = 1;
}
static const font_t *font(unsigned f) { if (!fonts_ready) fonts_init(); return &fonts[f < WF_COUNT ? f : 0]; }
int web_font_h(unsigned f) { return font(f)->h; }
int web_font_asc(unsigned f) { return font(f)->asc; }
int web_glyph_adv(unsigned f, uint16_t g) { return g < WF_GLYPHS ? font(f)->adv[g] : 0; }

/* a few look-alikes for characters the fonts do not have */
static uint32_t fold(uint32_t cp)
{
    if (cp == 0x2032 || cp == 0x2035) return '\'';
    if (cp == 0x2033) return '"';
    if (cp == 0x2010 || cp == 0x2011 || cp == 0x2012 || cp == 0x2212 || cp == 0x2015) return '-';
    if (cp == 0x2039) return '<';
    if (cp == 0x203a) return '>';
    if (cp == 0x00ad || cp == 0x200b || cp == 0x200c || cp == 0x200d || cp == 0xfeff) return 0;   /* invisible */
    if (cp >= 0x2000 && cp <= 0x200a) return ' ';
    if (cp == 0x202f || cp == 0x205f || cp == 0x3000) return ' ';
    if (cp == 0x2026) return cp;
    if (cp == 0x25cf || cp == 0x2219 || cp == 0x25e6 || cp == 0x2043) return 0x2022;
    if (cp == 0x2264) return '<';
    if (cp == 0x2265) return '>';
    if (cp == 0x00d7 + 0x10000) return 'x';
    /* Latin Extended-A letters not in the set: drop the accent */
    if (cp >= 0x100 && cp <= 0x17f) {
        static const char base[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
        uint32_t i = cp - 0x100;
        if (i < sizeof base - 1u) return (uint8_t)base[i];
    }
    return cp;
}
uint16_t web_glyph_of(uint32_t cp)
{
    unsigned lo = 0, hi = WF_GLYPHS, pass;
    for (pass = 0; pass < 2u; ++pass) {
        lo = 0; hi = WF_GLYPHS;
        while (lo < hi) {
            unsigned mid = (lo + hi) / 2u;
            if (wf_chars[mid] == cp) return (uint16_t)mid;
            if (wf_chars[mid] < cp) lo = mid + 1u; else hi = mid;
        }
        cp = fold(cp);
        if (!cp) return 0xffffu;          /* nothing to draw */
    }
    return (uint16_t)('?' - 32);
}
int web_text_w(unsigned f, const uint16_t *g, unsigned n)
{
    const font_t *ft = font(f); int w = 0; unsigned i;
    for (i = 0; i < n; ++i) if (g[i] < WF_GLYPHS) w += ft->adv[g[i]];
    return w;
}

/* --- drawing --------------------------------------------------------------- */
void web_fill(wsurf_t *s, int x, int y, int w, int h, uint8_t c)
{
    int x1 = x + w, y1 = y + h, yy;
    c = MAPC(c);
    if (x < s->cx0) x = s->cx0;
    if (y < s->cy0) y = s->cy0;
    if (x1 > s->cx1) x1 = s->cx1;
    if (y1 > s->cy1) y1 = s->cy1;
    if (x >= x1 || y >= y1) return;
    for (yy = y; yy < y1; ++yy) {
        uint8_t *d = s->pix + (uint32_t)yy * (uint32_t)s->pitch + (uint32_t)x;
        int n = x1 - x;
        uint32_t c4 = (uint32_t)c * 0x01010101u;
        while (n && ((uintptr_t)d & 3u)) { *d++ = c; --n; }
        while (n >= 4) { *(uint32_t *)(void *)d = c4; d += 4; n -= 4; }
        while (n--) *d++ = c;
    }
}
void web_frame(wsurf_t *s, int x, int y, int w, int h, uint8_t c)
{
    if (w <= 0 || h <= 0) return;
    web_fill(s, x, y, w, 1, c); web_fill(s, x, y + h - 1, w, 1, c);
    web_fill(s, x, y, 1, h, c); web_fill(s, x + w - 1, y, 1, h, c);
}
static void glyph(wsurf_t *s, int x, int y, const font_t *ft, uint16_t g, uint8_t c)
{
    int w = ft->w[g], nb = (w + 7) >> 3, r, h = ft->h;
    const uint8_t *b = ft->bits + ft->off[g];
    int gx = x + ft->xo[g];
    if (!w) return;
    if (gx >= s->cx1 || gx + w <= s->cx0 || y >= s->cy1 || y + h <= s->cy0) return;
    for (r = 0; r < h; ++r, b += nb) {
        int yy = y + r, k;
        uint8_t *d;
        if (yy < s->cy0 || yy >= s->cy1) continue;
        d = s->pix + (uint32_t)yy * (uint32_t)s->pitch;
        for (k = 0; k < nb; ++k) {
            unsigned v = b[k], bit;
            int xx = gx + k * 8;
            if (!v) continue;
            if (xx >= s->cx0 && xx + 8 <= s->cx1) {
                uint8_t *p = d + xx;
                if (v & 0x80) p[0] = c;
                if (v & 0x40) p[1] = c;
                if (v & 0x20) p[2] = c;
                if (v & 0x10) p[3] = c;
                if (v & 0x08) p[4] = c;
                if (v & 0x04) p[5] = c;
                if (v & 0x02) p[6] = c;
                if (v & 0x01) p[7] = c;
            } else for (bit = 0; bit < 8u; ++bit)
                if ((v & (0x80u >> bit)) && xx + (int)bit >= s->cx0 && xx + (int)bit < s->cx1) d[xx + (int)bit] = c;
        }
    }
}
int web_draw_glyphs(wsurf_t *s, int x, int y, unsigned f, uint8_t c, const uint16_t *g, unsigned n)
{
    const font_t *ft = font(f); unsigned i;
    c = MAPC(c);
    for (i = 0; i < n; ++i) {
        if (g[i] >= WF_GLYPHS) continue;
        if (x >= s->cx1) break;
        glyph(s, x, y, ft, g[i], c);
        x += ft->adv[g[i]];
    }
    return x;
}
int web_draw_utf8(wsurf_t *s, int x, int y, unsigned f, uint8_t c, const char *t, int maxw)
{
    const font_t *ft = font(f); int x0 = x;
    c = MAPC(c);
    uint16_t dots = web_glyph_of(0x2026);
    while (*t) {
        uint32_t cp = web_utf8_next(&t);
        uint16_t g = web_glyph_of(cp);
        if (g >= WF_GLYPHS) continue;
        if (maxw > 0 && x + ft->adv[g] - x0 > maxw - ft->adv[dots] && *t) {
            /* does the rest fit? */
            const char *q = t; int rest = ft->adv[g];
            while (*q) { uint16_t h = web_glyph_of(web_utf8_next(&q)); if (h < WF_GLYPHS) rest += ft->adv[h]; }
            if (x + rest - x0 > maxw) { glyph(s, x, y, ft, dots, c); return x + ft->adv[dots]; }
        }
        glyph(s, x, y, ft, g, c);
        x += ft->adv[g];
    }
    return x;
}
int web_utf8_w(unsigned f, const char *t)
{
    const font_t *ft = font(f); int w = 0;
    while (*t) { uint16_t g = web_glyph_of(web_utf8_next(&t)); if (g < WF_GLYPHS) w += ft->adv[g]; }
    return w;
}

void web_draw_page(wsurf_t *s, const wpage_t *p, int sx, int sy, int w, int h, int32_t scroll, int hover_link)
{
    uint32_t i;
    int ox0 = s->cx0, oy0 = s->cy0, ox1 = s->cx1, oy1 = s->cy1;
    s->cx0 = sx; s->cy0 = sy; s->cx1 = sx + w; s->cy1 = sy + h;
    if (s->cx0 < ox0) s->cx0 = ox0;
    if (s->cy0 < oy0) s->cy0 = oy0;
    if (s->cx1 > ox1) s->cx1 = ox1;
    if (s->cy1 > oy1) s->cy1 = oy1;
    web_fill(s, sx, sy, w, h, p->bg);
    /* table cells go back up the page: look at every item, skip by y */
    for (i = 0; i < p->nitems; ++i) {
        const witem_t *it = &p->items[i];
        int x = sx + it->x, y = sy + (int)(it->y - scroll);
        if (y + (int)it->h < sy || y >= sy + h) continue;
        switch (it->kind) {
        case WI_TEXT: {
            uint8_t c = it->color;
            int xe = web_draw_glyphs(s, x, y, it->font, c, p->glyphs + it->text, it->len);
            int base = y + web_font_asc(it->font) + 1;
            if ((it->flags & WF_UNDERLINE) || (it->link && it->link == hover_link))
                web_fill(s, x, base, xe - x, 1, c);
            if (it->flags & WF_STRIKE) web_fill(s, x, y + web_font_h(it->font) / 2, xe - x, 1, c);
            break; }
        case WI_RECT: web_fill(s, x, y, it->w, it->h, it->color); break;
        case WI_FRAME: web_frame(s, x, y, it->w, it->h, it->color); break;
        case WI_BULLET: web_fill(s, x, y, it->w, it->h, it->color); break;
        case WI_IMAGE: {
            const wimgref_t *im = it->text && it->text <= p->nimgtab ? &p->imgtab[it->text - 1u] : 0;
            if (im && im->state == WIS_OK && im->pix && im->w == it->w && im->h == it->h) {
                int r, x0 = x < s->cx0 ? s->cx0 : x, x1 = x + it->w > s->cx1 ? s->cx1 : x + it->w;
                if (x1 > x0) for (r = 0; r < it->h; ++r) {
                    int yy = y + r;
                    if (yy < s->cy0 || yy >= s->cy1) continue;
                    web_memcpy(s->pix + (uint32_t)yy * (uint32_t)s->pitch + (uint32_t)x0, im->pix + (uint32_t)r * it->w + (uint32_t)(x0 - x), (uint32_t)(x1 - x0));
                }
                if (it->link && it->link == hover_link) web_frame(s, x, y, it->w, it->h, WC_LINK);
            } else {
                web_fill(s, x, y, it->w, it->h, WC_PREBG);
                web_frame(s, x, y, it->w, it->h, it->link && it->link == hover_link ? WC_LINK :
                          im && (im->state == WIS_LOADING || im->state == WIS_QUEUED) ? WC_ORANGE : WC_BORDER);
            }
            break; }
        }
    }
    s->cx0 = ox0; s->cy0 = oy0; s->cx1 = ox1; s->cy1 = oy1;
}

/* --- helpers ---------------------------------------------------------------- */
uint32_t web_strlen(const char *s) { uint32_t n = 0; while (s[n]) ++n; return n; }
void web_strcpy(char *d, const char *s, uint32_t cap) { uint32_t i = 0; if (!cap) return; while (s[i] && i + 1u < cap) { d[i] = s[i]; ++i; } d[i] = 0; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int web_strieq(const char *a, const char *b) { while (*a && lower(*a) == lower(*b)) { ++a; ++b; } return !*a && !*b; }
int web_strnieq(const char *a, const char *b, uint32_t n) { while (n && *a && lower(*a) == lower(*b)) { ++a; ++b; --n; } return !n; }
void web_memcpy(void *d, const void *s, uint32_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; }
void web_memset(void *d, int v, uint32_t n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)v; }
uint32_t web_utf8_next(const char **sp)
{
    const uint8_t *s = (const uint8_t *)*sp; uint32_t c = *s++;
    if (c >= 0xc0 && c < 0xe0 && (s[0] & 0xc0) == 0x80) { c = (c & 0x1f) << 6 | (s[0] & 0x3f); s += 1; }
    else if (c >= 0xe0 && c < 0xf0 && (s[0] & 0xc0) == 0x80 && (s[1] & 0xc0) == 0x80) { c = (c & 0x0f) << 12 | (uint32_t)(s[0] & 0x3f) << 6 | (s[1] & 0x3f); s += 2; }
    else if (c >= 0xf0 && c < 0xf8 && (s[0] & 0xc0) == 0x80 && (s[1] & 0xc0) == 0x80 && (s[2] & 0xc0) == 0x80) {
        c = (c & 0x07) << 18 | (uint32_t)(s[0] & 0x3f) << 12 | (uint32_t)(s[1] & 0x3f) << 6 | (s[2] & 0x3f); s += 3; }
    *sp = (const char *)s;
    return c;
}

#ifdef __m68k__
/* the compiler turns struct copies into memcpy/memset calls; no libc here */
#include <stddef.h>
void *memcpy(void *d, const void *s, size_t n) { web_memcpy(d, s, (uint32_t)n); return d; }
void *memset(void *d, int v, size_t n) { web_memset(d, v, (uint32_t)n); return d; }
/* BearSSL needs these too */
void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *a = d; const uint8_t *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
int memcmp(const void *x, const void *y, size_t n)
{ const uint8_t *a = x, *b = y; for (; n; --n, ++a, ++b) if (*a != *b) return *a < *b ? -1 : 1; return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }
#endif
