/* web_css.c - the CSS subset of WebATOS (31.12.2026, stage B).  See web_css.h. */
#include "web.h"
#include "web_css.h"

typedef struct {
    uint8_t tag, comb, ncls, flags;      /* comb: how it joins the compound on its LEFT: 0 descendant, 1 child */
    uint32_t id;
    uint32_t cls[3];
} comp_t;
#define CF_LINK 1u
#define CF_ROOT 2u
typedef struct {
    uint32_t comp, delta, next;          /* next: bucket chain */
    uint32_t spec;
    uint32_t order;
    uint8_t ncomp, pad[3];
} rule_t;

static comp_t *comps; static uint32_t ncomps, maxcomps;
static rule_t *rules; static uint32_t nrules, maxrules;
static css_delta_t *deltas; static uint32_t ndeltas, maxdeltas;
#define HB_ID 512u
#define HB_CLS 2048u
#define HB_TAG 160u
static uint32_t *b_id, *b_cls, *b_tag, b_any;  /* heads: rule index + 1, 0 = empty */
static int16_t view_w;
static unsigned (*tag_lookup)(const char *);
#define NIL 0u

uint32_t css_hash(const char *s, uint32_t n)
{
    uint32_t h = 2166136261u, i;
    for (i = 0; i < n; ++i) { h ^= (uint8_t)s[i]; h *= 16777619u; }
    return h ? h : 1u;
}
void css_set_tag_lookup(unsigned (*fn)(const char *)) { tag_lookup = fn; }
uint32_t css_rules(void) { return nrules; }

void css_reset(void *mem, uint32_t bytes, int16_t page_w)
{
    uint8_t *m = (uint8_t *)(((uintptr_t)mem + 3u) & ~(uintptr_t)3u);
    uint32_t heads = (HB_ID + HB_CLS + HB_TAG) * 4u, rest;
    view_w = page_w;
    nrules = ncomps = ndeltas = 0; b_any = 0;
    maxrules = maxcomps = maxdeltas = 0;
    if (!mem || bytes < heads + 4096u) return;
    b_id = (uint32_t *)(void *)m; b_cls = b_id + HB_ID; b_tag = b_cls + HB_CLS;
    web_memset(m, 0, heads); m += heads;
    rest = bytes - heads - 8u;
    maxrules = rest * 3u / 10u / sizeof(rule_t);
    rules = (rule_t *)(void *)m; m += maxrules * sizeof(rule_t);
    maxcomps = rest * 4u / 10u / sizeof(comp_t);
    comps = (comp_t *)(void *)m; m += maxcomps * sizeof(comp_t);
    maxdeltas = rest * 3u / 10u / sizeof(css_delta_t);
    deltas = (css_delta_t *)(void *)m;
}

/* --- small parsing helpers ---------------------------------------------------- */
static int is_ws(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f'; }
static int is_name(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || (uint8_t)c >= 0x80 || c == '\\'; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int word_is(const char *s, uint32_t n, const char *w)
{ uint32_t i; for (i = 0; i < n; ++i) if (!w[i] || lower(s[i]) != w[i]) return 0; return !w[n]; }
static int has(const char *s, uint32_t n, const char *w)
{
    uint32_t k = web_strlen(w), i, j;
    for (i = 0; i + k <= n; ++i) { for (j = 0; j < k && lower(s[i + j]) == w[j]; ++j) {} if (j == k) return 1; }
    return 0;
}
/* number at s: value*100 (two decimals), unit pointer after it */
static int num100(const char *s, const char *e, int32_t *v, const char **after)
{
    int neg = 0, any = 0; int32_t n = 0, frac = 0, fd = 0;
    while (s < e && is_ws(*s)) ++s;
    if (s < e && (*s == '-' || *s == '+')) { neg = *s == '-'; ++s; }
    while (s < e && *s >= '0' && *s <= '9') { if (n < 1000000) n = n * 10 + (*s - '0'); ++s; any = 1; }
    if (s < e && *s == '.') { ++s; while (s < e && *s >= '0' && *s <= '9') { if (fd < 2) { frac = frac * 10 + (*s - '0'); ++fd; } ++s; any = 1; } }
    while (fd < 2) { frac *= 10; ++fd; }
    if (!any) return 0;
    *v = (n * 100 + frac) * (neg ? -1 : 1);
    *after = s;
    return 1;
}
/* length in px (percent -> -percent when allowed) */
static int length_px(const char *s, const char *e, int32_t *px, int allow_pct)
{
    int32_t v; const char *u;
    while (s < e && is_ws(*s)) ++s;
    if (e - s >= 4 && word_is(s, 4, "auto")) return 0;
    if (!num100(s, e, &v, &u)) return 0;
    if (u + 2 <= e && lower(u[0]) == 'p' && lower(u[1]) == 'x') *px = v / 100;
    else if (u + 3 <= e && lower(u[0]) == 'r' && lower(u[1]) == 'e' && lower(u[2]) == 'm') *px = v * 16 / 100;
    else if (u + 2 <= e && lower(u[0]) == 'e' && lower(u[1]) == 'm') *px = v * 16 / 100;
    else if (u + 2 <= e && lower(u[0]) == 'p' && lower(u[1]) == 't') *px = v * 4 / 300;
    else if (u < e && *u == '%') { if (!allow_pct) return 0; *px = -(v / 100); if (!*px) *px = 0; }
    else if (v == 0) *px = 0;
    else return 0;
    return 1;
}
static const struct { const char *n; uint32_t c; } named[] = {
    {"black", 0x000000}, {"white", 0xffffff}, {"red", 0xff0000}, {"green", 0x008000}, {"blue", 0x0000ff},
    {"gray", 0x808080}, {"grey", 0x808080}, {"silver", 0xc0c0c0}, {"maroon", 0x800000}, {"purple", 0x800080},
    {"fuchsia", 0xff00ff}, {"magenta", 0xff00ff}, {"lime", 0x00ff00}, {"olive", 0x808000}, {"yellow", 0xffff00},
    {"navy", 0x000080}, {"teal", 0x008080}, {"aqua", 0x00ffff}, {"cyan", 0x00ffff}, {"orange", 0xffa500},
    {"darkgray", 0xa9a9a9}, {"darkgrey", 0xa9a9a9}, {"lightgray", 0xd3d3d3}, {"lightgrey", 0xd3d3d3},
    {"dimgray", 0x696969}, {"darkblue", 0x00008b}, {"darkred", 0x8b0000}, {"darkgreen", 0x006400},
    {"whitesmoke", 0xf5f5f5}, {"gainsboro", 0xdcdcdc}, {"lightblue", 0xadd8e6}, {"lightyellow", 0xffffe0},
    {"beige", 0xf5f5dc}, {"brown", 0xa52a2a}, {"crimson", 0xdc143c}, {"steelblue", 0x4682b4},
    {"royalblue", 0x4169e1}, {"dodgerblue", 0x1e90ff}, {"slategray", 0x708090}, {"darkslategray", 0x2f4f4f},
    {"ivory", 0xfffff0}, {"snow", 0xfffafa}, {"linen", 0xfaf0e6}, {"aliceblue", 0xf0f8ff}, {"gold", 0xffd700},
    {"tomato", 0xff6347}, {"firebrick", 0xb22222}, {"indigo", 0x4b0082}, {"pink", 0xffc0cb},
    {"transparent", 0xff000000u}, {0, 0}
};
static int hexd(char c) { c = (char)lower(c); return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static int color(const char *s, const char *e, uint32_t *out)
{
    while (s < e && is_ws(*s)) ++s;
    if (s < e && *s == '#') {
        int d[8]; unsigned n = 0, i;
        ++s;
        while (s < e && n < 8u && hexd(*s) >= 0) d[n++] = hexd(*s++);
        if (s < e && is_name(*s)) return 0;
        if (n == 3u || n == 4u) {
            *out = (uint32_t)(d[0] * 17) << 16 | (uint32_t)(d[1] * 17) << 8 | (uint32_t)(d[2] * 17);
            if (n == 4u && d[3] < 8) *out = 0xff000000u;
            return 1;
        }
        if (n == 6u || n == 8u) {
            *out = 0;
            for (i = 0; i < 6u; ++i) *out = *out << 4 | (uint32_t)d[i];
            if (n == 8u && d[6] < 8) *out = 0xff000000u;
            return 1;
        }
        return 0;
    }
    if (e - s >= 4 && (word_is(s, 4, "rgb(") || (e - s >= 5 && word_is(s, 5, "rgba(")))) {
        int32_t v[4] = {0, 0, 0, 10000}; unsigned k = 0; const char *u;
        while (s < e && *s != '(') ++s;
        ++s;
        while (k < 4u && s < e && *s != ')') {
            if (num100(s, e, &v[k], &u)) {
                if (u < e && *u == '%') { v[k] = k < 3u ? v[k] * 255 / 10000 * 100 : v[k]; ++u; }
                ++k; s = u;
            } else ++s;
        }
        if (k < 3u) return 0;
        if (k == 4u && v[3] < 50) { *out = 0xff000000u; return 1; }
        for (k = 0; k < 3u; ++k) { v[k] /= 100; if (v[k] < 0) v[k] = 0; if (v[k] > 255) v[k] = 255; }
        *out = (uint32_t)v[0] << 16 | (uint32_t)v[1] << 8 | (uint32_t)v[2];
        return 1;
    }
    {   uint32_t n = 0, i;
        while (s + n < e && is_name(s[n])) ++n;
        for (i = 0; named[i].n; ++i) if (word_is(s, n, named[i].n)) { *out = named[i].c; return 1; }
    }
    return 0;
}

/* --- declarations ----------------------------------------------------------------- */
static void decl(css_delta_t *d, const char *n, uint32_t nl, const char *v, const char *ve, uint8_t *pos_abs, uint8_t *tiny)
{
    int32_t px;
    uint32_t vl = (uint32_t)(ve - v);
    while (v < ve && is_ws(*v)) { ++v; --vl; }
    while (ve > v && is_ws(ve[-1])) { --ve; --vl; }
    if (vl >= 3u && (has(v, vl, "var(") || has(v, vl, "calc("))) {
        if (!(word_is(n, nl, "display"))) return;
    }
    if (word_is(n, nl, "display")) {
        d->set |= S_DISPLAY;
        if (word_is(v, vl, "none")) d->display = D_NONE;
        else if (word_is(v, vl, "block") || word_is(v, vl, "flex") || word_is(v, vl, "grid") || word_is(v, vl, "flow-root")) d->display = D_BLOCK;
        else if (word_is(v, vl, "list-item")) d->display = D_LISTITEM;
        else if (word_is(v, vl, "table")) d->display = D_TABLE;
        else if (word_is(v, vl, "table-row")) d->display = D_ROW;
        else if (word_is(v, vl, "table-cell")) d->display = D_CELL;
        else if (has(v, vl, "inline") || word_is(v, vl, "contents")) d->display = D_INLINE;
        else d->set &= (uint16_t)~S_DISPLAY;
    } else if (word_is(n, nl, "visibility")) {
        if (word_is(v, vl, "hidden") || word_is(v, vl, "collapse")) { d->set |= S_HIDDEN; d->hidden = 1; }
        else if (word_is(v, vl, "visible")) { d->set |= S_HIDDEN; d->hidden = 0; }
    } else if (word_is(n, nl, "color")) {
        uint32_t c; if (color(v, ve, &c) && c != 0xff000000u) { d->set |= S_COLOR; d->color = c; }
    } else if (word_is(n, nl, "background-color") || word_is(n, nl, "background")) {
        uint32_t c; const char *q = v;
        /* "background: url(...) #fff no-repeat": look for a colour among the words */
        while (q < ve) {
            const char *w = q; while (w < ve && is_ws(*w)) ++w;
            q = w; while (q < ve && !is_ws(*q)) { if (*q == '(') { while (q < ve && *q != ')') ++q; } if (q < ve) ++q; }
            if (q > w && color(w, q, &c)) { d->set |= S_BG; d->bg = c; break; }
            if (q == w) break;
        }
        if (!(d->set & S_BG) && word_is(v, vl, "none")) { d->set |= S_BG; d->bg = 0xff000000u; }
    } else if (word_is(n, nl, "font-weight")) {
        int32_t w100; const char *u;
        d->set |= S_WEIGHT;
        if (word_is(v, vl, "bold") || word_is(v, vl, "bolder")) d->bold = 1;
        else if (num100(v, ve, &w100, &u)) d->bold = w100 >= 60000;
        else d->bold = 0;
    } else if (word_is(n, nl, "font-style")) {
        d->set |= S_ITALIC; d->italic = has(v, vl, "italic") || has(v, vl, "oblique");
    } else if (word_is(n, nl, "font-family")) {
        if (has(v, vl, "mono") || has(v, vl, "courier") || has(v, vl, "consolas") || has(v, vl, "menlo")) { d->set |= S_MONO; d->mono = 1; }
        else { d->set |= S_MONO; d->mono = 0; }
    } else if (word_is(n, nl, "font-size") || word_is(n, nl, "font")) {
        int32_t val; const char *u = v, *q = v;
        static const struct { const char *k; uint16_t px16; } kw[] = {
            {"xx-small", 9 * 16}, {"x-small", 10 * 16}, {"small", 13 * 16}, {"medium", 16 * 16}, {"large", 18 * 16},
            {"x-large", 24 * 16}, {"xx-large", 32 * 16}, {0, 0}};
        unsigned i;
        if (word_is(n, nl, "font")) {
            /* "font: italic bold 12px/1.5 Arial": the size is the word with a unit before '/' or the family */
            if (has(v, vl, "bold")) { d->set |= S_WEIGHT; d->bold = 1; }
            if (has(v, vl, "italic")) { d->set |= S_ITALIC; d->italic = 1; }
            if (has(v, vl, "mono") || has(v, vl, "courier")) { d->set |= S_MONO; d->mono = 1; }
            while (q < ve && !(*q >= '0' && *q <= '9') && *q != '.') ++q;
            if (q >= ve) return;
            v = q;
        }
        if (word_is(n, nl, "font-size")) for (i = 0; kw[i].k; ++i) if (word_is(v, vl, kw[i].k)) {
            d->set |= S_SIZE; d->size = kw[i].px16; return; }
        if (word_is(v, vl, "smaller")) { d->set |= S_SIZE; d->size = 0x8000u | 83u; return; }
        if (word_is(v, vl, "larger")) { d->set |= S_SIZE; d->size = 0x8000u | 120u; return; }
        if (!num100(v, ve, &val, &u) || val <= 0) return;
        if (u + 2 <= ve && lower(u[0]) == 'p' && lower(u[1]) == 'x') { d->size = (uint16_t)(val * 16 / 100); }
        else if (u + 3 <= ve && lower(u[0]) == 'r' && lower(u[1]) == 'e' && lower(u[2]) == 'm') { d->size = (uint16_t)(val * 16 * 16 / 100); }
        else if (u + 2 <= ve && lower(u[0]) == 'e' && lower(u[1]) == 'm') { d->size = (uint16_t)(0x8000u | (uint32_t)(val > 50000 ? 500 : val)); }
        else if (u < ve && *u == '%') { d->size = (uint16_t)(0x8000u | (uint32_t)(val / 100 > 500 ? 500 : val / 100)); }
        else if (u + 2 <= ve && lower(u[0]) == 'p' && lower(u[1]) == 't') { d->size = (uint16_t)(val * 16 * 4 / 300); }
        else if (u + 2 <= ve && lower(u[0]) == 'v' && lower(u[1]) == 'w') { d->size = (uint16_t)(val * view_w / 100 * 16 / 100); }
        else return;
        if (!(d->size & 0x8000u) && d->size > 0x7fffu) d->size = 0x7fffu;
        d->set |= S_SIZE;
    } else if (word_is(n, nl, "text-align")) {
        d->set |= S_ALIGN;
        d->align = (has(v, vl, "center") ? 1u : (has(v, vl, "right") || has(v, vl, "end")) ? 2u : 0u);
    } else if (word_is(n, nl, "text-decoration") || word_is(n, nl, "text-decoration-line")) {
        d->set |= S_DECO;
        d->deco = has(v, vl, "underline") ? 1u : has(v, vl, "line-through") ? 2u : 0u;
    } else if (word_is(n, nl, "white-space")) {
        d->set |= S_PRE; d->pre = has(v, vl, "pre") && !has(v, vl, "pre-line");
    } else if (word_is(n, nl, "list-style") || word_is(n, nl, "list-style-type")) {
        d->set |= S_LIST; d->list_none = has(v, vl, "none");
    } else if (word_is(n, nl, "margin-left") || word_is(n, nl, "padding-left") || word_is(n, nl, "margin") || word_is(n, nl, "padding")) {
        /* the left edge: margin/padding shorthands give the 4th value (or the 2nd) */
        const char *w[4]; const char *we[4]; unsigned k = 0; const char *q = v;
        while (q < ve && k < 4u) {
            while (q < ve && is_ws(*q)) ++q;
            if (q >= ve) break;
            w[k] = q; while (q < ve && !is_ws(*q)) ++q; we[k] = q; ++k;
        }
        if (!k) return;
        {   unsigned pick = (word_is(n, nl, "margin") || word_is(n, nl, "padding")) ? (k == 4u ? 3u : k >= 2u ? 1u : 0u) : 0u;
            if (length_px(w[pick], we[pick], &px, 0)) {
                if (px < -40) { if (px <= -999) { d->set |= S_HIDDEN; d->hidden = 1; } return; }
                if (px > 200) px = 200;
                if (px < 0) px = 0;
                d->set |= S_INDENT;
                /* margin and padding add up: keep them in two halves of 'indent' */
                if (n[0] == 'm' || n[0] == 'M') d->indent = (int16_t)((d->indent & 0xff) | (px & 0xff) << 8);
                else d->indent = (int16_t)((d->indent & 0xff00) | (px & 0xff));
            }
        }
    } else if (word_is(n, nl, "position")) {
        if (word_is(v, vl, "absolute") || word_is(v, vl, "fixed")) *pos_abs = 1;
    } else if (word_is(n, nl, "clip") || word_is(n, nl, "clip-path")) {
        if (!word_is(v, vl, "auto") && !word_is(v, vl, "none")) *tiny = 1;
    } else if (word_is(n, nl, "width") || word_is(n, nl, "height")) {
        if (length_px(v, ve, &px, n[0] == 'w')) {
            if (px >= 0 && px <= 1) *tiny = 1;
            if (n[0] == 'w') { d->set |= S_WIDTH; d->width = (int16_t)(px > 4000 ? 4000 : px); }
            if (n[0] == 'h' && px == 0) *tiny |= 2u;
        }
    } else if (word_is(n, nl, "left") || word_is(n, nl, "top") || word_is(n, nl, "text-indent")) {
        if (length_px(v, ve, &px, 0) && px <= -999) { if (n[0] == 't' && n[1] == 'e') { d->set |= S_HIDDEN; d->hidden = 1; } else *tiny = 1; }
    } else if (word_is(n, nl, "overflow")) {
        if (word_is(v, vl, "hidden")) *tiny |= 4u;
    } else if (word_is(n, nl, "border") || word_is(n, nl, "border-collapse")) {
        if (word_is(n, nl, "border")) { d->set |= S_BORDER; d->border = !(word_is(v, vl, "none") || word_is(v, vl, "0")); }
    }
}
/* parse "a:b; c:d !important" into a normal and an important delta */
static void decls(const char *s, const char *e, css_delta_t *norm, css_delta_t *imp)
{
    uint8_t pa = 0, ti = 0, pa2 = 0, ti2 = 0;
    while (s < e) {
        const char *n, *ne, *v, *ve; int important = 0;
        while (s < e && (is_ws(*s) || *s == ';')) ++s;
        n = s;
        while (s < e && *s != ':' && *s != ';' && *s != '}') ++s;
        ne = s;
        while (ne > n && is_ws(ne[-1])) --ne;
        if (s >= e || *s != ':') { while (s < e && *s != ';') ++s; continue; }
        v = ++s;
        {   int par = 0; char q = 0;
            while (s < e) {
                if (q) { if (*s == q) q = 0; }
                else if (*s == '"' || *s == '\'') q = *s;
                else if (*s == '(') ++par;
                else if (*s == ')') --par;
                else if (*s == ';' && par <= 0) break;
                ++s;
            }
        }
        ve = s;
        {   const char *x = ve;
            while (x > v && is_ws(x[-1])) --x;
            if (x - v >= 10 && word_is(x - 10, 10, "!important")) { important = 1; ve = x - 10; }
        }
        if (ne > n && n[0] != '-') decl(important ? imp : norm, n, (uint32_t)(ne - n), v, ve, important ? &pa2 : &pa, important ? &ti2 : &ti);
    }
    if ((pa && ti) || (ti & 6u) == 6u) { norm->set |= S_HIDDEN; norm->hidden = 1; }
    if ((pa2 && ti2) || (ti2 & 6u) == 6u) { imp->set |= S_HIDDEN; imp->hidden = 1; }
}
void css_inline(const char *s, css_delta_t *out)
{
    css_delta_t n, imp; extern void css_merge(css_delta_t *, const css_delta_t *);
    web_memset(&n, 0, sizeof n); web_memset(&imp, 0, sizeof imp);
    decls(s, s + web_strlen(s), &n, &imp);
    css_merge(out, &n); css_merge(out, &imp);
}
void css_merge(css_delta_t *o, const css_delta_t *d)
{
    uint16_t s = d->set;
    if (!s) return;
    if (s & S_DISPLAY) o->display = d->display;
    if (s & S_COLOR) o->color = d->color;
    if (s & S_BG) o->bg = d->bg;
    if (s & S_WEIGHT) o->bold = d->bold;
    if (s & S_ITALIC) o->italic = d->italic;
    if (s & S_SIZE) o->size = d->size;
    if (s & S_MONO) o->mono = d->mono;
    if (s & S_ALIGN) o->align = d->align;
    if (s & S_DECO) o->deco = d->deco;
    if (s & S_PRE) o->pre = d->pre;
    if (s & S_LIST) o->list_none = d->list_none;
    if (s & S_INDENT) {
        if (d->indent & 0xff00) o->indent = (int16_t)((o->indent & 0xff) | (d->indent & 0xff00));
        if (d->indent & 0x00ff) o->indent = (int16_t)((o->indent & 0xff00) | (d->indent & 0xff));
    }
    if (s & S_HIDDEN) o->hidden = d->hidden;
    if (s & S_WIDTH) o->width = d->width;
    if (s & S_BORDER) o->border = d->border;
    o->set |= s;
}

/* --- selectors ------------------------------------------------------------------------ */
static int sel_compound(const char *s, const char *e, comp_t *c, uint32_t *spec)
{
    char name[24];
    web_memset(c, 0, sizeof *c);
    while (s < e) {
        if (*s == '*') { ++s; continue; }
        if (*s == '.' || *s == '#') {
            char k = *s++; const char *a = s;
            while (s < e && is_name(*s)) ++s;
            if (s == a) return 0;
            if (k == '#') { c->id = css_hash(a, (uint32_t)(s - a)); *spec += 0x10000u; }
            else { if (c->ncls >= 3u) return 0; c->cls[c->ncls++] = css_hash(a, (uint32_t)(s - a)); *spec += 0x100u; }
            continue;
        }
        if (*s == ':') {
            const char *a = ++s;
            if (s < e && *s == ':') return 0;                         /* ::before... */
            while (s < e && is_name(*s)) ++s;
            if (word_is(a, (uint32_t)(s - a), "link") || word_is(a, (uint32_t)(s - a), "visited") || word_is(a, (uint32_t)(s - a), "any-link")) { c->flags |= CF_LINK; *spec += 0x100u; continue; }
            if (word_is(a, (uint32_t)(s - a), "root")) { c->flags |= CF_ROOT; *spec += 0x100u; continue; }
            return 0;                                                 /* :hover, :not(), :nth-child()... */
        }
        if (*s == '[') return 0;
        if (is_name(*s)) {
            const char *a = s; unsigned n = 0;
            while (s < e && is_name(*s)) { if (n < sizeof name - 1u) name[n++] = (char)lower(*s); ++s; }
            name[n] = 0;
            c->tag = (uint8_t)(tag_lookup ? tag_lookup(name) : 0u);
            if (!c->tag) return 0;                                    /* unknown element: never matches */
            *spec += 1u; (void)a;
            continue;
        }
        return 0;
    }
    return 1;
}
static void add_rule(const char *s, const char *e, uint32_t delta, uint32_t order, int important)
{
    comp_t tmp[6]; unsigned n = 0; uint32_t spec = 0, i; uint8_t comb = 0;
    while (s < e) {
        const char *a;
        while (s < e && is_ws(*s)) ++s;
        if (s >= e) break;
        if (*s == '>') { comb = 1; ++s; continue; }
        if (*s == '+' || *s == '~') return;                          /* siblings: not supported */
        a = s;
        while (s < e && !is_ws(*s) && *s != '>' && *s != '+' && *s != '~') {
            if (*s == '(' ) { while (s < e && *s != ')') ++s; }
            if (s < e && *s == '[') { while (s < e && *s != ']') ++s; }
            if (s < e) ++s;
        }
        if (n >= 6u || !sel_compound(a, s, &tmp[n], &spec)) return;
        tmp[n].comb = comb; comb = 0;
        ++n;
    }
    if (!n || nrules >= maxrules || ncomps + n > maxcomps) return;
    {   rule_t *r = &rules[nrules];
        comp_t *last = &tmp[n - 1u];
        uint32_t *head;
        r->comp = ncomps; r->ncomp = (uint8_t)n; r->delta = delta; r->order = order;
        r->spec = spec + (important ? 0x1000000u : 0u);
        for (i = 0; i < n; ++i) comps[ncomps++] = tmp[i];
        if (last->id) head = &b_id[last->id % HB_ID];
        else if (last->ncls) head = &b_cls[last->cls[0] % HB_CLS];
        else if (last->tag) head = &b_tag[last->tag % HB_TAG];
        else head = &b_any;
        r->next = *head; *head = nrules + 1u;
        ++nrules;
    }
}
static uint32_t rule_order;
static void style_rule(const char *sel, const char *sel_e, const char *body, const char *body_e)
{
    css_delta_t n, imp; uint32_t dn = 0xffffffffu, di = 0xffffffffu;
    web_memset(&n, 0, sizeof n); web_memset(&imp, 0, sizeof imp);
    decls(body, body_e, &n, &imp);
    if (n.set && ndeltas < maxdeltas) { deltas[ndeltas] = n; dn = ndeltas++; }
    if (imp.set && ndeltas < maxdeltas) { deltas[ndeltas] = imp; di = ndeltas++; }
    if (dn == 0xffffffffu && di == 0xffffffffu) return;
    ++rule_order;
    while (sel < sel_e) {
        const char *a = sel; int par = 0;
        while (sel < sel_e && (par || *sel != ',')) { if (*sel == '(') ++par; else if (*sel == ')') --par; ++sel; }
        if (dn != 0xffffffffu) add_rule(a, sel, dn, rule_order, 0);
        if (di != 0xffffffffu) add_rule(a, sel, di, rule_order, 1);
        if (sel < sel_e) ++sel;
    }
}

/* --- stylesheet ---------------------------------------------------------------------------- */
static const char *cp, *ce;
static void skip_ws(void)
{
    for (;;) {
        while (cp < ce && is_ws(*cp)) ++cp;
        if (cp + 1 < ce && cp[0] == '/' && cp[1] == '*') {
            cp += 2; while (cp + 1 < ce && !(cp[0] == '*' && cp[1] == '/')) ++cp;
            cp = cp + 2 <= ce ? cp + 2 : ce; continue;
        }
        if (cp + 3 < ce && cp[0] == '<' && cp[1] == '!' && cp[2] == '-' && cp[3] == '-') { cp += 4; continue; }
        if (cp + 2 < ce && cp[0] == '-' && cp[1] == '-' && cp[2] == '>') { cp += 3; continue; }
        break;
    }
}
/* from '{' to after its matching '}' */
static const char *block_end(const char *s)
{
    int depth = 0; char q = 0;
    while (s < ce) {
        if (q) { if (*s == '\\') ++s; else if (*s == q) q = 0; }
        else if (*s == '"' || *s == '\'') q = *s;
        else if (*s == '/' && s + 1 < ce && s[1] == '*') { s += 2; while (s + 1 < ce && !(s[0] == '*' && s[1] == '/')) ++s; ++s; }
        else if (*s == '{') ++depth;
        else if (*s == '}') { if (--depth <= 0) return s + 1; }
        ++s;
    }
    return ce;
}
static int media_ok(const char *s, const char *e)
{
    /* any comma-separated query true -> true */
    while (s < e) {
        const char *a = s; int ok = 1; uint32_t n;
        while (s < e && *s != ',') ++s;
        n = (uint32_t)(s - a);
        if ((has(a, n, "print") || has(a, n, "speech")) && !has(a, n, "screen")) ok = 0;
        if (has(a, n, "not ")) ok = 0;
        if (has(a, n, "prefers-color-scheme") && has(a, n, "dark")) ok = 0;
        {   const char *q = a; int32_t px;
            while (q < s) {
                int mx = 0, mn = 0;
                if (s - q >= 9 && word_is(q, 9, "max-width")) { mx = 1; q += 9; }
                else if (s - q >= 9 && word_is(q, 9, "min-width")) { mn = 1; q += 9; }
                else { ++q; continue; }
                while (q < s && (*q == ':' || is_ws(*q))) ++q;
                if (length_px(q, s, &px, 0)) {
                    if (mx && view_w > px) ok = 0;
                    if (mn && view_w < px) ok = 0;
                }
            }
        }
        if (ok) return 1;
        if (s < e) ++s;
    }
    return 0;
}
static void sheet(const char *end, int depth)
{
    const char *save_ce = ce;
    ce = end;
    while (cp < ce) {
        skip_ws();
        if (cp >= ce) break;
        if (*cp == '}') { ++cp; continue; }
        if (*cp == '@') {
            const char *a = ++cp, *pre, *b;
            while (cp < ce && is_name(*cp)) ++cp;
            pre = cp;
            while (cp < ce && *cp != '{' && *cp != ';') ++cp;
            if (cp >= ce) break;
            if (*cp == ';') { ++cp; continue; }                   /* @import, @charset */
            b = block_end(cp);
            if (depth < 4 && ((word_is(a, (uint32_t)(pre - a), "media") && media_ok(pre, cp)) || word_is(a, (uint32_t)(pre - a), "supports") ||
                              word_is(a, (uint32_t)(pre - a), "layer") || word_is(a, (uint32_t)(pre - a), "container"))) {
                ++cp;
                sheet(b - 1 > cp ? b - 1 : cp, depth + 1);
                ce = end;
            }
            cp = b;
            continue;
        }
        {   const char *sel = cp, *sel_e, *body;
            while (cp < ce && *cp != '{') { if (*cp == '}' ) break; ++cp; }
            if (cp >= ce || *cp != '{') { ++cp; continue; }
            sel_e = cp; body = cp + 1;
            cp = block_end(cp);
            style_rule(sel, sel_e, body, cp - 1 >= body ? cp - 1 : body);
        }
    }
    ce = save_ce;
}
void css_parse(const char *s, uint32_t len)
{
    if (!maxrules) return;
    cp = s; ce = s + len;
    sheet(s + len, 0);
}

/* --- matching -------------------------------------------------------------------------------- */
static int comp_ok(const comp_t *c, const css_elem_t *e)
{
    unsigned i, k;
    if (c->tag && c->tag != e->tag) return 0;
    if (c->id && c->id != e->id) return 0;
    if ((c->flags & CF_LINK) && !e->link) return 0;
    if ((c->flags & CF_ROOT) && !e->root) return 0;
    for (i = 0; i < c->ncls; ++i) {
        for (k = 0; k < e->ncls && e->cls[k] != c->cls[i]; ++k) {}
        if (k == e->ncls) return 0;
    }
    return 1;
}
static int rule_ok(const rule_t *r, const css_elem_t *st, unsigned depth)
{
    int ci = (int)r->ncomp - 1, pos = (int)depth - 1;
    const comp_t *c = &comps[r->comp];
    if (!comp_ok(&c[ci], &st[pos])) return 0;
    while (ci > 0) {
        uint8_t comb = c[ci].comb;
        --ci;
        if (comb == 1u) { --pos; if (pos < 0 || !comp_ok(&c[ci], &st[pos])) return 0; }
        else {
            --pos;
            while (pos >= 0 && !comp_ok(&c[ci], &st[pos])) --pos;
            if (pos < 0) return 0;
        }
    }
    return 1;
}
#define MATCH_MAX 96u
static uint32_t hits[MATCH_MAX]; static unsigned nhits;
static void scan(uint32_t head, const css_elem_t *st, unsigned depth)
{
    while (head && nhits < MATCH_MAX) {
        const rule_t *r = &rules[head - 1u];
        if (rule_ok(r, st, depth)) hits[nhits++] = head - 1u;
        head = r->next;
    }
}
int css_match(const css_elem_t *st, unsigned depth, css_delta_t *out)
{
    const css_elem_t *e = &st[depth - 1u];
    unsigned i, j;
    if (!nrules) return 0;
    nhits = 0;
    if (e->id) scan(b_id[e->id % HB_ID], st, depth);
    for (i = 0; i < e->ncls; ++i) {
        for (j = 0; j < i && e->cls[j] % HB_CLS != e->cls[i] % HB_CLS; ++j) {}
        if (j == i) scan(b_cls[e->cls[i] % HB_CLS], st, depth);
    }
    scan(b_tag[e->tag % HB_TAG], st, depth);
    scan(b_any, st, depth);
    if (!nhits) return 0;
    /* cascade: specificity, then source order */
    for (i = 1; i < nhits; ++i) {
        uint32_t h = hits[i]; const rule_t *a = &rules[h];
        for (j = i; j > 0; --j) {
            const rule_t *b = &rules[hits[j - 1u]];
            if (b->spec < a->spec || (b->spec == a->spec && b->order <= a->order)) break;
            hits[j] = hits[j - 1u];
        }
        hits[j] = h;
    }
    for (i = 0; i < nhits; ++i) if (!i || hits[i] != hits[i - 1u]) css_merge(out, &deltas[rules[hits[i]].delta]);
    return 1;
}
