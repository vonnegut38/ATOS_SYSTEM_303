/* web_html.c - HTML tokenizer and layout for WEB.APP (31.12.2026).
 *
 * One pass, no DOM: the tokenizer feeds tags and text straight into the
 * layout, which keeps a stack of open elements (style, indent, link) and
 * builds lines of text runs.  A finished line gets its baseline and goes to
 * the display list (wpage_t.items, in document order).
 * Tolerant like a browser: unknown tags are ignored, missing end tags are
 * implied (P, LI, TD, TR, DT/DD, OPTION), stray end tags are dropped.
 * Stage A: no CSS yet (only the style of the tags and align=), tables as
 * rows of cells side by side, images as their alt text, forms as boxes.
 */
#include "web.h"
#include "web_css.h"
#include "web_tables.inc"

/* --- tags -------------------------------------------------------------------- */
enum {
    T_NONE, T_A, T_ABBR, T_ADDRESS, T_ARTICLE, T_ASIDE, T_B, T_BASE, T_BIG, T_BLOCKQUOTE, T_BODY, T_BR,
    T_BUTTON, T_CAPTION, T_CENTER, T_CITE, T_CODE, T_DD, T_DEL, T_DETAILS, T_DFN, T_DIV, T_DL, T_DT, T_EM,
    T_FIELDSET, T_FIGCAPTION, T_FIGURE, T_FONT, T_FOOTER, T_FORM, T_FRAME, T_H1, T_H2, T_H3, T_H4, T_H5, T_H6,
    T_HEAD, T_HEADER, T_HR, T_HTML, T_I, T_IFRAME, T_IMG, T_INPUT, T_INS, T_KBD, T_LABEL, T_LEGEND, T_LI,
    T_LINK, T_MAIN, T_MARK, T_META, T_NAV, T_NOSCRIPT, T_OBJECT, T_OL, T_OPTION, T_P, T_PRE, T_Q, T_S,
    T_SAMP, T_SCRIPT, T_SECTION, T_SELECT, T_SMALL, T_SPAN, T_STRIKE, T_STRONG, T_STYLE, T_SUB, T_SUMMARY,
    T_SUP, T_SVG, T_TABLE, T_TBODY, T_TD, T_TEMPLATE, T_TEXTAREA, T_TFOOT, T_TH, T_THEAD, T_TITLE, T_TR,
    T_TT, T_U, T_UL, T_VAR, T_WBR, T_XMP, T_PLAINTEXT, T_LISTING, T_NOFRAMES, T_EMBED, T_CANVAS, T_VIDEO,
    T_AUDIO, T_MATH, T_DIALOG, T_MENU, T_HGROUP, T_SOURCE, T_PICTURE, T_AREA, T_MAP, T_PARAM, T_COL,
    T_COLGROUP, T_OPTGROUP, T_DATALIST, T_OUTPUT, T_PROGRESS, T_METER, T_TIME, T_NOBR, T_CENTERX, T_COUNT
};
static const char tag_names[] =
    "\0a\0abbr\0address\0article\0aside\0b\0base\0big\0blockquote\0body\0br\0button\0caption\0center\0cite\0code\0"
    "dd\0del\0details\0dfn\0div\0dl\0dt\0em\0fieldset\0figcaption\0figure\0font\0footer\0form\0frame\0h1\0h2\0h3\0"
    "h4\0h5\0h6\0head\0header\0hr\0html\0i\0iframe\0img\0input\0ins\0kbd\0label\0legend\0li\0link\0main\0mark\0"
    "meta\0nav\0noscript\0object\0ol\0option\0p\0pre\0q\0s\0samp\0script\0section\0select\0small\0span\0strike\0"
    "strong\0style\0sub\0summary\0sup\0svg\0table\0tbody\0td\0template\0textarea\0tfoot\0th\0thead\0title\0tr\0"
    "tt\0u\0ul\0var\0wbr\0xmp\0plaintext\0listing\0noframes\0embed\0canvas\0video\0audio\0math\0dialog\0menu\0"
    "hgroup\0source\0picture\0area\0map\0param\0col\0colgroup\0optgroup\0datalist\0output\0progress\0meter\0"
    "time\0nobr\0";

#define P_BLOCK 1u      /* starts and ends a block */
#define P_VOID 2u       /* no end tag */
#define P_RAW 4u        /* raw text until </tag> (script, style...) */
#define P_HIDE 8u       /* content not shown */
static uint8_t tag_prop(unsigned t)
{
    switch (t) {
    case T_ADDRESS: case T_ARTICLE: case T_ASIDE: case T_BLOCKQUOTE: case T_CAPTION: case T_CENTER: case T_DD:
    case T_DETAILS: case T_DIV: case T_DL: case T_DT: case T_FIELDSET: case T_FIGCAPTION: case T_FIGURE:
    case T_FOOTER: case T_FORM: case T_H1: case T_H2: case T_H3: case T_H4: case T_H5: case T_H6: case T_HEADER:
    case T_LEGEND: case T_LI: case T_MAIN: case T_NAV: case T_OL: case T_P: case T_PRE: case T_SECTION:
    case T_SUMMARY: case T_TABLE: case T_TR: case T_UL: case T_XMP: case T_LISTING: case T_PLAINTEXT:
    case T_DIALOG: case T_MENU: case T_HGROUP: case T_BODY: case T_HTML: case T_NOSCRIPT:
        return P_BLOCK;
    case T_BR: case T_HR: case T_IMG: case T_INPUT: case T_META: case T_LINK: case T_BASE: case T_WBR:
    case T_EMBED: case T_SOURCE: case T_AREA: case T_PARAM: case T_COL: case T_FRAME:
        return P_VOID;
    case T_SCRIPT: case T_STYLE: case T_TEXTAREA: case T_TITLE: case T_NOFRAMES:
        return P_RAW | P_HIDE;
    case T_HEAD: case T_SELECT: case T_TEMPLATE: case T_SVG: case T_MATH: case T_CANVAS: case T_VIDEO:
    case T_AUDIO: case T_DATALIST: case T_IFRAME: case T_OBJECT: case T_MAP: case T_COLGROUP:
        return P_HIDE;
    default: return 0;
    }
}
static unsigned tag_id(const char *n)
{
    const char *s = tag_names + 1; unsigned id = 1;
    while (*s) {
        if (web_strieq(s, n)) return id;
        while (*s) ++s;
        ++s; ++id;
    }
    return T_NONE;
}

/* --- charset ------------------------------------------------------------------------ */
enum { CS_UTF8, CS_LATIN1, CS_LATIN2, CS_CP1250, CS_CP1252 };
static unsigned cs;
static int cs_fixed;                      /* charset from HTTP: <meta> does not override */
static unsigned cs_of(const char *n)
{
    if (!n) return CS_UTF8;
    if (web_strnieq(n, "utf-8", 5) || web_strnieq(n, "utf8", 4)) return CS_UTF8;
    if (web_strnieq(n, "iso-8859-2", 10) || web_strnieq(n, "latin2", 6) || web_strnieq(n, "iso8859-2", 9)) return CS_LATIN2;
    if (web_strnieq(n, "windows-1250", 12) || web_strnieq(n, "cp1250", 6) || web_strnieq(n, "x-cp1250", 8)) return CS_CP1250;
    if (web_strnieq(n, "windows-1252", 12) || web_strnieq(n, "cp1252", 6)) return CS_CP1252;
    if (web_strnieq(n, "iso-8859-1", 10) || web_strnieq(n, "latin1", 6) || web_strnieq(n, "us-ascii", 8) || web_strnieq(n, "iso8859-1", 9)) return CS_CP1252;
    return CS_UTF8;
}
/* next code point of the source at *i */
static uint32_t src_cp(const uint8_t *s, uint32_t len, uint32_t *i)
{
    uint32_t c = s[*i];
    if (c < 0x80) { ++*i; return c; }
    if (cs == CS_UTF8) {
        unsigned n = c >= 0xf0 ? 3u : c >= 0xe0 ? 2u : c >= 0xc0 ? 1u : 0u, k;
        uint32_t v = n == 3u ? c & 7u : n == 2u ? c & 15u : c & 31u;
        if (!n || *i + n >= len) { ++*i; return cs_cp1252[c - 128u]; }
        for (k = 1; k <= n; ++k) {
            if (*i + k >= len || (s[*i + k] & 0xc0) != 0x80) { ++*i; return cs_cp1252[c - 128u]; }
            v = v << 6 | (s[*i + k] & 0x3fu);
        }
        *i += n + 1u;
        return v;
    }
    ++*i;
    if (cs == CS_LATIN2) return cs_latin2[c - 128u];
    if (cs == CS_CP1250) return cs_cp1250[c - 128u];
    return cs_cp1252[c - 128u];
}
/* &name; or &#123; at s[*i] == '&' -> code point, or '&' itself */
static uint32_t entity(const uint8_t *s, uint32_t len, uint32_t *i)
{
    uint32_t j = *i + 1u, v = 0;
    if (j < len && s[j] == '#') {
        int hex = 0; unsigned digits = 0;
        ++j;
        if (j < len && (s[j] == 'x' || s[j] == 'X')) { hex = 1; ++j; }
        while (j < len && digits < 8u) {
            unsigned c = s[j], d;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (hex && (c | 32u) >= 'a' && (c | 32u) <= 'f') d = (c | 32u) - 'a' + 10u;
            else break;
            v = v * (hex ? 16u : 10u) + d; ++j; ++digits;
        }
        if (!digits) { ++*i; return '&'; }
        if (j < len && s[j] == ';') ++j;
        *i = j;
        if (v >= 128u && v < 160u) v = cs_cp1252[v - 128u];   /* as browsers do */
        return v ? v : 0xfffd;
    } else {
        char name[12]; unsigned n = 0;
        const char *e = ent_names; unsigned k;
        while (j < len && n < 11u && ((s[j] >= 'a' && s[j] <= 'z') || (s[j] >= 'A' && s[j] <= 'Z') || (s[j] >= '0' && s[j] <= '9')))
            name[n++] = (char)s[j++];
        name[n] = 0;
        if (!n) { ++*i; return '&'; }
        for (k = 0; k < ENT_COUNT; ++k) {
            const char *a = e, *b = name;
            while (*a && *a == *b) { ++a; ++b; }
            if (!*a && !*b) {
                if (j < len && s[j] == ';') ++j;
                *i = j;
                return ent_cps[k];
            }
            while (*e) ++e;
            ++e;
        }
        ++*i; return '&';
    }
}
/* decode into UTF-8 (attribute values) */
static unsigned put_utf8(char *o, unsigned at, unsigned cap, uint32_t c)
{
    if (c < 0x80) { if (at + 1u < cap) o[at++] = (char)c; }
    else if (c < 0x800) { if (at + 2u < cap) { o[at++] = (char)(0xc0 | c >> 6); o[at++] = (char)(0x80 | (c & 63u)); } }
    else if (c < 0x10000) { if (at + 3u < cap) { o[at++] = (char)(0xe0 | c >> 12); o[at++] = (char)(0x80 | (c >> 6 & 63u)); o[at++] = (char)(0x80 | (c & 63u)); } }
    else if (at + 4u < cap) { o[at++] = (char)(0xf0 | c >> 18); o[at++] = (char)(0x80 | (c >> 12 & 63u)); o[at++] = (char)(0x80 | (c >> 6 & 63u)); o[at++] = (char)(0x80 | (c & 63u)); }
    o[at] = 0;
    return at;
}

/* --- layout state -------------------------------------------------------------- */
typedef struct {
    uint8_t tag, color, align, bgc;       /* bgc: palette index of the background behind (contrast) */
    uint8_t pre, hide, list, cells;       /* list: 0 none 1 ul 2 ol */
    uint8_t bold, italic, mono, deco;     /* deco: 1 underline 2 line-through */
    uint8_t block, list_none, table, pad;
    int16_t left, right;                  /* indents (from the page edges) */
    int16_t px;                           /* font size, CSS px */
    uint16_t link, list_n;
    int32_t bg_item;                      /* WI_RECT of this block's background, or -1 */
    css_elem_t el;                        /* for CSS matching */
} frame_t;
#define STACK 64u
static frame_t st[STACK];
static css_elem_t est[STACK];             /* the CSS view of st[] */
static unsigned sp;                       /* st[sp-1] = current */

#define LINE_MAX 200u
static witem_t line[LINE_MAX];
static unsigned nline;
static int lx;                            /* next x on the line (absolute) */
static int line_left;                     /* x where this line started */
static int32_t cy;                        /* top of the next line */
static int pend_v;                        /* vertical space owed before the next line */
static int pend_space;                    /* a collapsed space is owed */
static int pend_gap;                      /* gap before the next run (px) */
static int first_block;
static int pre_nl;                        /* a newline right after <pre> is not shown */
static wpage_t *pg;
static int16_t page_w;
static const uint8_t *src_s; static uint32_t src_n, src_pos;   /* source, position after the current tag */
#define MARKER 0x80u                      /* item flag: absolute x (list marker) */
static uint16_t img_tag;                  /* text of an image placeholder: image index + 1 */

static frame_t *cur(void) { return &st[sp - 1u]; }
static unsigned font_of(const frame_t *f)
{
    if (f->mono) return WF_MONO;
    if (f->px >= 26) return WF_H1;
    if (f->px >= 19) return WF_H2;
    if (f->bold) return WF_BOLD;
    if (f->italic) return WF_ITALIC;
    if (f->px && f->px <= 13) return WF_SMALL;
    return WF_NORMAL;
}
static int left_edge(void) { return 8 + cur()->left; }
static int right_edge(void) { int r = page_w - 8 - cur()->right; return r > left_edge() + 24 ? r : left_edge() + 24; }

/* colours: nearest palette entry (0 black, 1 white, the browser's 236..255) */
static uint8_t pal_index(uint32_t rgb)
{
    static uint32_t last_rgb = 0xffffffffu; static uint8_t last_i;
    int r = (int)(rgb >> 16 & 255), g = (int)(rgb >> 8 & 255), b = (int)(rgb & 255);
    uint32_t best = 0xffffffffu; uint8_t bi = WC_BLACK; unsigned i;
    if (rgb == last_rgb) return last_i;
    for (i = 0; i < 22u; ++i) {
        uint16_t v = i == 0u ? 0x000u : i == 1u ? 0xfffu : web_palette[i - 2u];
        int pr = (v >> 8 & 15) * 17, pg2 = (v >> 4 & 15) * 17, pb = (v & 15) * 17;
        uint32_t d = (uint32_t)((r - pr) * (r - pr) * 3 + (g - pg2) * (g - pg2) * 4 + (b - pb) * (b - pb) * 2);
        if (i - 2u == WC_BAR - WC_BASE || i - 2u == WC_BAR2 - WC_BASE || i - 2u == WC_TAB - WC_BASE || i - 2u == WC_SEL - WC_BASE) continue;
        if (d < best) { best = d; bi = (uint8_t)(i == 0u ? WC_BLACK : i == 1u ? WC_WHITE : WC_BASE + i - 2u); }
    }
    last_rgb = rgb; last_i = bi;
    return bi;
}
static int luma(uint8_t c)
{
    uint16_t v = c == WC_BLACK ? 0 : c == WC_WHITE ? 0xfff : c >= WC_BASE ? web_palette[c - WC_BASE] : 0;
    return (v >> 8 & 15) * 3 + (v >> 4 & 15) * 4 + (v & 15) * 2;
}

static witem_t *new_item(void)
{
    if (pg->nitems >= pg->maxitems) { pg->truncated = 1; return 0; }
    return &pg->items[pg->nitems++];
}
static void flush_line(int force_h)
{
    unsigned i; int asc = 0, desc = 0, shift = 0, used = 0;
    frame_t *f = cur();
    if (!nline) {
        if (force_h) { cy += pend_v + force_h; pend_v = 0; }
        lx = line_left = left_edge(); pend_space = 0; pend_gap = 0;
        return;
    }
    for (i = 0; i < nline; ++i) {
        int a, d;
        if (line[i].kind != WI_TEXT && line[i].kind != WI_IMAGE && line[i].kind != WI_FRAME) continue;
        if (line[i].kind == WI_TEXT) { a = web_font_asc(line[i].font); d = web_font_h(line[i].font) - a; }
        else { a = line[i].h - 3; d = 3; }
        if (a > asc) asc = a;
        if (d > desc) desc = d;
        if (!(line[i].flags & MARKER) && line[i].x + line[i].w > used) used = line[i].x + line[i].w;
    }
    if (!asc) { asc = web_font_asc(WF_NORMAL); desc = web_font_h(WF_NORMAL) - asc; }
    if (f->align && !f->pre) {
        int room = right_edge() - used;
        if (room > 0) shift = f->align == 1u ? room / 2 : room;
    }
    cy += pend_v; pend_v = 0;
    for (i = 0; i < nline; ++i) {
        witem_t *it = new_item();
        if (!it) break;
        *it = line[i];
        if (!(it->flags & MARKER)) it->x = (int16_t)(it->x + shift);
        it->flags &= (uint8_t)~MARKER;
        if (it->kind == WI_TEXT) it->y = cy + asc - web_font_asc(it->font);
        else if (it->kind == WI_BULLET) it->y = cy + asc - 6;
        else it->y = cy + asc + 3 - it->h;
    }
    cy += asc + desc + 1;
    nline = 0;
    lx = line_left = left_edge();
    pend_space = 0; pend_gap = 0;
}
static void block_break(int v)
{
    flush_line(0);
    if (first_block) { first_block = 0; v = 0; }
    if (v > pend_v) pend_v = v;
}
static witem_t *line_add(uint8_t kind)
{
    witem_t *it;
    if (nline >= LINE_MAX) flush_line(0);
    it = &line[nline++];
    web_memset(it, 0, sizeof *it);
    it->kind = kind;
    first_block = 0;
    return it;
}

/* --- text ------------------------------------------------------------------------- */
#define WORD_MAX 96u
static uint16_t word[WORD_MAX];
static unsigned nword;
static void put_glyphs(const uint16_t *g, unsigned n, int w)
{
    frame_t *f = cur();
    unsigned font = font_of(f);
    uint8_t flags = (uint8_t)((f->deco == 1u ? WF_UNDERLINE : 0) | (f->deco == 2u ? WF_STRIKE : 0));
    uint8_t color = f->color;
    uint16_t sp_g = web_glyph_of(' ');
    int spw = (pend_space && nline) ? web_glyph_adv(font, sp_g) : 0;
    witem_t *last = nline ? &line[nline - 1u] : 0;
    /* keep text readable on its background */
    {   int d = luma(color) - luma(f->bgc);
        if (d < 0) d = -d;
        if (d < 30) color = luma(f->bgc) > 70 ? WC_BLACK : WC_WHITE; }
    if (pend_gap && nline) spw = pend_gap;
    if (nline && lx + spw + w > right_edge()) { flush_line(0); spw = 0; }
    if (pg->nglyphs + n + 1u > pg->maxglyphs) { pg->truncated = 1; return; }
    if (last && nline && last->kind == WI_TEXT && last->font == font && last->color == color && last->flags == flags &&
        last->link == f->link && last->pad == img_tag && last->text + last->len == pg->nglyphs && !pend_gap && last->len + n + 1u < 0xffffu) {
        if (spw) { pg->glyphs[pg->nglyphs++] = sp_g; last->len++; }
        web_memcpy(pg->glyphs + pg->nglyphs, g, n * 2u);
        pg->nglyphs += n; last->len = (uint16_t)(last->len + n); last->w = (uint16_t)(last->w + spw + w);
    } else {
        witem_t *it = line_add(WI_TEXT);
        it->font = (uint8_t)font; it->color = color; it->flags = flags; it->link = f->link;
        it->x = (int16_t)(lx + spw); it->w = (uint16_t)w; it->h = (uint16_t)web_font_h(font);
        it->text = pg->nglyphs; it->len = (uint16_t)n; it->pad = img_tag;
        web_memcpy(pg->glyphs + pg->nglyphs, g, n * 2u);
        pg->nglyphs += n;
    }
    lx += spw + w;
    pend_space = 0; pend_gap = 0;
}
static void word_end(void)
{
    unsigned font, i, start = 0;
    int w;
    if (!nword) return;
    font = font_of(cur());
    w = web_text_w(font, word, nword);
    /* a word wider than the line (long URL): break it by characters */
    if (w > right_edge() - left_edge()) {
        int room = right_edge() - lx - (nline ? web_glyph_adv(font, web_glyph_of(' ')) : 0), acc = 0;
        for (i = 0; i < nword; ++i) {
            int a = web_glyph_adv(font, word[i]);
            if (acc + a > room && i > start) {
                put_glyphs(word + start, i - start, acc);
                flush_line(0);
                start = i; acc = 0; room = right_edge() - lx;
            }
            acc += a;
        }
        put_glyphs(word + start, nword - start, acc);
    } else put_glyphs(word, nword, w);
    nword = 0;
}
static void close_head(void);
static void text_cp(uint32_t cp)
{
    frame_t *f = cur();
    if (f->hide && f->tag == T_HEAD && cp != ' ' && cp != '\n' && cp != '\r' && cp != '\t') { close_head(); f = cur(); }
    if (f->hide) return;
    if (f->pre) {
        if (cp == '\r') return;
        if (pre_nl) { pre_nl = 0; if (cp == '\n') return; }
        if (cp == '\n') { word_end(); flush_line(web_font_h(font_of(f)) + 1); return; }
        if (cp == '\t') { unsigned k; for (k = 0; k < 4u; ++k) text_cp(' '); return; }
        if (cp == ' ' || cp == 0xa0) {      /* pre: spaces are glyphs, a line can break there */
            uint16_t g = web_glyph_of(' '); unsigned fn = font_of(f);
            word_end();
            put_glyphs(&g, 1, web_glyph_adv(fn, g));
            return;
        }
    } else if (cp == ' ' || cp == '\n' || cp == '\r' || cp == '\t' || cp == '\f') {
        word_end();
        if (nline) pend_space = 1;
        return;
    }
    {   uint16_t g = web_glyph_of(cp);
        if (g == 0xffffu) return;
        if (nword >= WORD_MAX) word_end();
        word[nword++] = g;
        /* allow a break after these inside long words */
        if (!f->pre && (cp == '/' || cp == '-' || cp == '?' || cp == '&') && nword > 20u) word_end();
    }
}
static void text_utf8(const char *s)
{ while (*s) text_cp(web_utf8_next(&s)); }

/* --- attributes ------------------------------------------------------------------------ */
#define ATTR_MAX 16u
#define ATTR_BUF 4096u
static char attr_buf[ATTR_BUF];
static const char *attr_n[ATTR_MAX], *attr_v[ATTR_MAX];
static unsigned nattr;
static const char *attr(const char *name)
{ unsigned i; for (i = 0; i < nattr; ++i) if (web_strieq(attr_n[i], name)) return attr_v[i]; return 0; }
static int attr_int(const char *name, int def)
{
    const char *v = attr(name); int n = 0, any = 0;
    if (!v) return def;
    while (*v == ' ') ++v;
    while (*v >= '0' && *v <= '9') { n = n * 10 + (*v++ - '0'); any = 1; if (n > 10000) break; }
    return any ? n : def;
}

/* --- elements ----------------------------------------------------------------------------- */
static uint16_t add_link(const char *href)
{
    uint32_t n = web_strlen(href) + 1u;
    if (pg->nlinks >= pg->maxlinks || pg->nstr + n > pg->maxstr) { pg->truncated = 1; return 0; }
    pg->links[pg->nlinks].href = pg->nstr;
    web_memcpy(pg->str + pg->nstr, href, n);
    pg->nstr += n;
    return (uint16_t)++pg->nlinks;
}
static int in_scope(unsigned tag, const unsigned *stops)
{
    unsigned i, k;
    for (i = sp; i > 1u; --i) {
        if (st[i - 1u].tag == tag) return (int)i - 1;
        for (k = 0; stops[k]; ++k) if (st[i - 1u].tag == stops[k]) return -1;
    }
    return -1;
}

/* --- tables: column widths from a scan of the table's source, then cells side by side --- */
#define TMAXC 32u
#define TNEST 8u
typedef struct {
    int16_t x0, w;
    int16_t colx[TMAXC], colw[TMAXC];
    uint8_t ncols, border, pad, space;
    uint8_t col, in_row, ncell, pad2;
    int32_t row_top, row_bot;
    int32_t row_bg;                       /* WI_RECT of the row, or -1 */
    int32_t cell_bg[TMAXC];
    int16_t cell_x[TMAXC], cell_w[TMAXC];
} tctx_t;
static tctx_t tctx[TNEST];
static unsigned ntab;

static int tag_at(const uint8_t *s, uint32_t n, uint32_t i, char *name, int *end, uint32_t *after)
{
    unsigned k = 0;
    ++i;
    *end = 0;
    if (i < n && s[i] == '/') { *end = 1; ++i; }
    while (i < n && k < 11u && (((s[i] | 32u) >= 'a' && (s[i] | 32u) <= 'z') || (s[i] >= '0' && s[i] <= '9'))) name[k++] = (char)(s[i++] | 32u);
    name[k] = 0;
    {   char q = 0;
        while (i < n) { if (q) { if (s[i] == (uint8_t)q) q = 0; } else if (s[i] == '"' || s[i] == '\'') q = (char)s[i]; else if (s[i] == '>') break; ++i; }
    }
    *after = i < n ? i + 1u : n;
    return k > 0;
}
static int tag_attr_int(const uint8_t *s, uint32_t a, uint32_t b, const char *name, int *pct)
{
    uint32_t n = web_strlen(name), i;
    *pct = 0;
    for (i = a; i + n < b; ++i)
        if (web_strnieq((const char *)s + i, name, n) && (s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '\n') && s[i + n] == '=') {
            int v = 0; i += n + 1u;
            while (i < b && (s[i] == '"' || s[i] == '\'' || s[i] == ' ')) ++i;
            while (i < b && s[i] >= '0' && s[i] <= '9') { v = v * 10 + (s[i] - '0'); if (v > 100000) break; ++i; }
            if (i < b && s[i] == '%') *pct = 1;
            return v;
        }
    return -1;
}
static void table_measure(tctx_t *t, int avail, int fixed_w)
{
    int32_t mx[TMAXC], mn[TMAXC], fw[TMAXC];
    uint32_t i = src_pos, after;
    int depth = 1, in_cell = 0, col = 0, span = 1, bold = 0, cw = -1;
    int32_t line_w = 0, cell_max = 0, word_w = 0, cell_min = 0;
    unsigned c, ncols = 0;
    int spw = web_glyph_adv(WF_NORMAL, web_glyph_of(' '));
    for (c = 0; c < TMAXC; ++c) { mx[c] = 0; mn[c] = 0; fw[c] = -1; }
#define COMMIT() do { if (in_cell) { if (word_w > cell_min) cell_min = word_w; if (line_w > cell_max) cell_max = line_w; \
        if (bold) { cell_max = cell_max * 11 / 10; cell_min = cell_min * 11 / 10; } \
        if (col < (int)TMAXC) { if (span == 1) { if (cell_max > mx[col]) mx[col] = cell_max; if (cell_min > mn[col]) mn[col] = cell_min; } \
            if (cw > 0 && span == 1 && cw > fw[col]) fw[col] = cw; } \
        col += span; if ((unsigned)col > ncols) ncols = (unsigned)(col > (int)TMAXC ? (int)TMAXC : col); } \
        in_cell = 0; line_w = cell_max = word_w = cell_min = 0; } while (0)
    while (i < src_n) {
        uint8_t ch = src_s[i];
        if (ch == '<') {
            char name[12]; int end;
            if (i + 3u < src_n && src_s[i + 1] == '!' && src_s[i + 2] == '-' && src_s[i + 3] == '-') {
                i += 4; while (i + 2u < src_n && !(src_s[i] == '-' && src_s[i + 1] == '-' && src_s[i + 2] == '>')) ++i;
                i += 3; continue;
            }
            if (!tag_at(src_s, src_n, i, name, &end, &after)) { ++i; continue; }
            if (!end && (web_strieq(name, "script") || web_strieq(name, "style"))) {
                uint32_t k = after;
                while (k + 8u < src_n && !(src_s[k] == '<' && src_s[k + 1] == '/' && web_strnieq((const char *)src_s + k + 2, name, web_strlen(name)))) ++k;
                i = k; continue;
            }
            if (web_strieq(name, "table")) {
                if (end) { if (--depth == 0) { COMMIT(); break; } }
                else ++depth;
                if (word_w > cell_min) cell_min = word_w;
                if (line_w > cell_max) cell_max = line_w;
                line_w = word_w = 0;
                i = after; continue;
            }
            if (depth == 1 && (web_strieq(name, "td") || web_strieq(name, "th") || web_strieq(name, "tr"))) {
                COMMIT();
                if (!end && name[1] == 'r') col = 0;
                if (!end && name[1] != 'r') {
                    int pct;
                    in_cell = 1; bold = name[1] == 'h';
                    span = tag_attr_int(src_s, i, after, "colspan", &pct); if (span < 1) span = 1; if (span > 16) span = 16;
                    cw = tag_attr_int(src_s, i, after, "width", &pct); if (pct) cw = cw * avail / 100;
                }
                i = after; continue;
            }
            if (web_strieq(name, "br") || web_strieq(name, "p") || web_strieq(name, "div") || web_strieq(name, "li") ||
                (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) || web_strieq(name, "tr") || web_strieq(name, "ul")) {
                if (word_w > cell_min) cell_min = word_w;
                if (line_w > cell_max) cell_max = line_w;
                line_w = word_w = 0;
            }
            if (web_strieq(name, "img") || web_strieq(name, "input") || web_strieq(name, "select")) {
                int pct, w = tag_attr_int(src_s, i, after, "width", &pct);
                if (w < 0 || pct) w = name[0] == 'i' && name[1] == 'n' ? 150 : name[0] == 's' ? 120 : 0;
                if (w > avail) w = avail;
                if (w > word_w) word_w = w;
                line_w += w;
            }
            i = after; continue;
        }
        if (!in_cell) { ++i; continue; }
        if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') {
            if (word_w > cell_min) cell_min = word_w;
            word_w = 0;
            if (line_w) line_w += spw;
            while (i < src_n && (src_s[i] == ' ' || src_s[i] == '\n' || src_s[i] == '\r' || src_s[i] == '\t')) ++i;
            continue;
        }
        if (ch == '&') { unsigned k = 0; while (i < src_n && src_s[i] != ';' && k < 9u) { ++i; ++k; } ++i; word_w += 7; line_w += 7; continue; }
        if (ch < 0x80) { int a = web_glyph_adv(WF_NORMAL, (uint16_t)(ch >= 32u ? ch - 32u : 0u)); word_w += a; line_w += a; }
        else if (ch >= 0xc0) { word_w += 7; line_w += 7; }
        ++i;
    }
    COMMIT();
#undef COMMIT
    if (!ncols) ncols = 1;
    t->ncols = (uint8_t)ncols;
    {   int32_t summin = 0, summax = 0, target, extra = t->pad * 2 + (t->border ? 2 : 0);
        int32_t room = avail - (int32_t)(ncols + 1u) * t->space;
        for (c = 0; c < ncols; ++c) {
            if (fw[c] > 0) { mn[c] = mx[c] = fw[c] - extra > mn[c] ? fw[c] - extra : mn[c]; }
            mn[c] += extra; mx[c] += extra;
            if (mn[c] < 12) mn[c] = 12;
            if (mx[c] < mn[c]) mx[c] = mn[c];
            summin += mn[c]; summax += mx[c];
        }
        target = fixed_w > 0 ? fixed_w - (int32_t)(ncols + 1u) * t->space : (summax < room ? summax : room);
        if (target > room) target = room;
        if (target < 24) target = 24;
        for (c = 0; c < ncols; ++c) {
            int32_t w;
            if (summax <= target) w = mx[c] + (summax ? (target - summax) * mx[c] / summax : 0) * (fixed_w > 0);
            else if (summin >= target) w = summin ? mn[c] * target / summin : target / (int32_t)ncols;
            else w = mn[c] + (mx[c] - mn[c]) * (target - summin) / (summax - summin);
            t->colw[c] = (int16_t)(w < 8 ? 8 : w);
        }
    }
}
static void row_close(tctx_t *t)
{
    unsigned i;
    if (!t->in_row) return;
    for (i = 0; i < t->ncell; ++i) {
        if (t->cell_bg[i] >= 0) { witem_t *it = &pg->items[t->cell_bg[i]]; it->y = t->row_top; it->h = (uint16_t)(t->row_bot - t->row_top); }
        if (t->border) {
            witem_t *it = new_item();
            if (it) { web_memset(it, 0, sizeof *it); it->kind = WI_FRAME; it->color = WC_BORDER;
                it->x = t->cell_x[i]; it->w = (uint16_t)t->cell_w[i]; it->y = t->row_top; it->h = (uint16_t)(t->row_bot - t->row_top); }
        }
    }
    if (t->row_bg >= 0) { witem_t *it = &pg->items[t->row_bg]; it->y = t->row_top; it->h = (uint16_t)(t->row_bot - t->row_top); }
    cy = t->row_bot + t->space;
    pend_v = 0; t->in_row = 0;
}
static void row_open(tctx_t *t, int bg)
{
    if (t->in_row) row_close(t);
    flush_line(0);
    t->row_top = cy + pend_v; pend_v = 0;
    t->row_bot = t->row_top; t->col = 0; t->ncell = 0; t->in_row = 1; t->row_bg = -1;
    if (bg >= 0) {
        witem_t *it = new_item();
        if (it) { web_memset(it, 0, sizeof *it); it->kind = WI_RECT; it->color = (uint8_t)bg; it->x = t->x0; it->w = (uint16_t)t->w; t->row_bg = (int32_t)(it - pg->items); }
    }
}

/* --- the element stack --------------------------------------------------------------------- */
static void close_frame(void)
{
    frame_t *f = cur();
    unsigned t = f->tag;
    word_end();
    if (sp <= 1u) return;
    if ((t == T_TD || t == T_TH) && f->table) {
        tctx_t *tc = &tctx[ntab - 1u];
        int32_t b;
        flush_line(0);
        b = cy + tc->pad;
        if (b > tc->row_bot) tc->row_bot = b;
        --sp;
        lx = line_left = left_edge();
        return;
    }
    if (t == T_TR && f->table) { --sp; row_close(&tctx[ntab - 1u]); lx = line_left = left_edge(); return; }
    if (t == T_TABLE && f->table) {
        tctx_t *tc = &tctx[ntab - 1u];
        flush_line(0);
        row_close(tc);
        if (f->bg_item >= 0) { witem_t *it = &pg->items[f->bg_item]; it->h = (uint16_t)(cy - it->y); }
        --ntab; --sp;
        nline = 0; lx = line_left = left_edge();
        pend_v = 0; block_break(6);
        return;
    }
    if (f->block) {
        int v = 0;
        if (t == T_P || t == T_UL || t == T_OL || t == T_DL || t == T_BLOCKQUOTE || t == T_PRE || t == T_FORM || t == T_FIGURE) v = 8;
        else if (t >= T_H1 && t <= T_H6) v = 6;
        block_break(v);
        if (f->bg_item >= 0) { witem_t *it = &pg->items[f->bg_item]; int32_t h = cy - it->y; it->h = (uint16_t)(h > 0 ? h : 0); cy += 2; }
        --sp;
        if (!nline) { lx = line_left = left_edge(); }
    } else {
        /* a block tag shown inline (menus: li { display:inline }) keeps a gap */
        int gap = (tag_prop(t) & P_BLOCK) || t == T_LI;
        --sp;
        if (gap && nline) pend_gap = 10;
    }
}
static void pop_to(int idx) { while ((int)sp > idx && sp > 1u) close_frame(); }
/* HTML5 "in head": anything that does not belong in <head> closes it */
static void close_head(void)
{
    unsigned i;
    for (i = sp; i > 1u; --i) if (st[i - 1u].tag == T_HEAD) { pop_to((int)i - 1); return; }
}
static unsigned list_depth(void)
{ unsigned i, d = 0; for (i = 0; i < sp; ++i) if (st[i].list) ++d; return d; }

static void elem_info(css_elem_t *e, unsigned t)
{
    const char *v;
    web_memset(e, 0, sizeof *e);
    e->tag = (uint8_t)t;
    e->root = t == T_HTML;
    e->link = t == T_A && attr("href") != 0;
    if ((v = attr("id")) != 0 && *v) e->id = css_hash(v, web_strlen(v));
    if ((v = attr("class")) != 0) {
        while (*v && e->ncls < 4u) {
            const char *a;
            while (*v == ' ' || *v == '\t' || *v == '\n') ++v;
            a = v;
            while (*v && *v != ' ' && *v != '\t' && *v != '\n') ++v;
            if (v > a) e->cls[e->ncls++] = css_hash(a, (uint32_t)(v - a));
        }
    }
}
/* presentational attributes as CSS (bgcolor=, color=, text=, width=, border=) */
static void attr_css(unsigned t, css_delta_t *d)
{
    const char *v; char tmp[80];
    if ((v = attr("bgcolor")) != 0) { web_strcpy(tmp, "background-color:", sizeof tmp); web_strcpy(tmp + 17, v, sizeof tmp - 17u); css_inline(tmp, d); }
    if ((t == T_FONT && (v = attr("color")) != 0) || (t == T_BODY && (v = attr("text")) != 0)) {
        web_strcpy(tmp, "color:", sizeof tmp); web_strcpy(tmp + 6, v, sizeof tmp - 6u); css_inline(tmp, d); }
    if ((t == T_TABLE || t == T_TD || t == T_TH) && (v = attr("width")) != 0) {
        int px = 0, pct = 0; while (*v >= '0' && *v <= '9') { px = px * 10 + (*v++ - '0'); if (px > 5000) break; }
        if (*v == '%') pct = 1;
        if (px) { d->set |= S_WIDTH; d->width = (int16_t)(pct ? -px : px); }
    }
    if (t == T_TABLE && (v = attr("border")) != 0) { d->set |= S_BORDER; d->border = *v != '0'; }
    if (t == T_FONT && (v = attr("size")) != 0) {
        static const uint8_t sz[8] = {16, 10, 13, 16, 18, 24, 32, 48};
        int n = 0, rel = 0;
        if (*v == '+') rel = 1; else if (*v == '-') rel = -1;
        if (rel) ++v;
        while (*v >= '0' && *v <= '9') n = n * 10 + (*v++ - '0');
        n = rel ? 3 + rel * n : n;
        if (n < 1) n = 1;
        if (n > 7) n = 7;
        d->set |= S_SIZE; d->size = (uint16_t)(sz[n] * 16);
    }
    if (attr("hidden")) { d->set |= S_DISPLAY; d->display = D_NONE; }
}
static void apply_delta(frame_t *f, const frame_t *parent, const css_delta_t *d, int block)
{
    uint16_t s = d->set;
    if (s & S_COLOR) f->color = pal_index(d->color);
    if (s & S_WEIGHT) f->bold = d->bold;
    if (s & S_ITALIC) f->italic = d->italic;
    if (s & S_MONO) f->mono = d->mono;
    if (s & S_SIZE) {
        if (d->size & 0x8000u) f->px = (int16_t)(parent->px * (d->size & 0x7fffu) / 100);
        else f->px = (int16_t)(d->size / 16u);
        if (f->px < 6) f->px = 6;
        if (f->px > 96) f->px = 96;
    }
    if (s & S_ALIGN) f->align = d->align;
    if (s & S_DECO) f->deco = d->deco;
    if (s & S_PRE) f->pre = d->pre;
    if (s & S_LIST) f->list_none = d->list_none;
    if ((s & S_HIDDEN) && d->hidden) f->hide = 1;
    if ((s & S_INDENT) && block) {
        int add = (d->indent >> 8 & 0xff) + (d->indent & 0xff);
        if (add > 120) add = 120;
        if (f->left + add < page_w / 2) f->left = (int16_t)(f->left + add);
    }
}
static int bg_of(const css_delta_t *d, const frame_t *parent)
{
    uint8_t c;
    if (!(d->set & S_BG) || d->bg == 0xff000000u) return -1;
    c = pal_index(d->bg);
    return c == parent->bgc ? -1 : c;
}
static frame_t *push(unsigned tag)
{
    frame_t *f;
    if (sp >= STACK) return 0;
    st[sp] = st[sp - 1u];
    f = &st[sp];
    f->tag = (uint8_t)tag; f->cells = 0; f->block = 0; f->table = 0; f->bg_item = -1; f->list = 0;
    ++sp;
    return f;
}
static void open_tag(unsigned t)
{
    static const unsigned stop_p[] = {T_DIV, T_TD, T_TH, T_LI, T_BLOCKQUOTE, T_TABLE, T_BUTTON, T_BODY, 0};
    static const unsigned stop_li[] = {T_UL, T_OL, T_MENU, 0};
    static const unsigned stop_td[] = {T_TR, T_TABLE, 0};
    static const unsigned stop_tr[] = {T_TABLE, 0};
    static const unsigned stop_dl[] = {T_DL, 0};
    static const unsigned stop_opt[] = {T_SELECT, T_DATALIST, 0};
    static const unsigned stop_a[] = {T_BODY, 0};
    uint8_t prop = tag_prop(t);
    frame_t *f, *parent;
    const char *v;
    int idx, block, display, bg;
    css_delta_t d;
    css_elem_t el;
    if (t != T_TITLE && t != T_META && t != T_LINK && t != T_STYLE && t != T_SCRIPT && t != T_BASE &&
        t != T_NOSCRIPT && t != T_TEMPLATE && t != T_HEAD && t != T_HTML) close_head();
    /* implied end tags */
    if ((prop & P_BLOCK) && t != T_LI && t != T_TR) { idx = in_scope(T_P, stop_p); if (idx > 0) pop_to(idx); }
    if (t == T_LI && (idx = in_scope(T_LI, stop_li)) > 0) pop_to(idx);
    if (t == T_LI && (idx = in_scope(T_P, stop_p)) > 0) pop_to(idx);
    if ((t == T_TD || t == T_TH || t == T_TR) && (idx = in_scope(T_TD, stop_td)) > 0) pop_to(idx);
    if ((t == T_TD || t == T_TH || t == T_TR) && (idx = in_scope(T_TH, stop_td)) > 0) pop_to(idx);
    if (t == T_TR && (idx = in_scope(T_TR, stop_tr)) > 0) pop_to(idx);
    if ((t == T_DT || t == T_DD) && ((idx = in_scope(T_DT, stop_dl)) > 0 || (idx = in_scope(T_DD, stop_dl)) > 0)) pop_to(idx);
    if (t == T_OPTION && (idx = in_scope(T_OPTION, stop_opt)) > 0) pop_to(idx);
    if (t == T_A && (idx = in_scope(T_A, stop_a)) > 0) pop_to(idx);   /* no nested links */
    word_end();
    parent = cur();

    /* style: CSS rules, presentational attributes, then style="" */
    elem_info(&el, t);
    web_memset(&d, 0, sizeof d);
    if (sp < STACK && !parent->hide) {
        est[sp] = el;
        (void)css_match(est, sp + 1u, &d);
        attr_css(t, &d);
        if ((v = attr("style")) != 0) css_inline(v, &d);
    }
    /* display */
    display = (prop & P_HIDE) ? D_NONE : t == T_LI ? D_LISTITEM : t == T_TABLE ? D_TABLE : (prop & P_BLOCK) ? D_BLOCK : D_INLINE;
    if (d.set & S_DISPLAY) {
        if (d.display == D_NONE) display = D_NONE;
        else if (t != T_TABLE && t != T_TR && t != T_TD && t != T_TH && !(prop & P_HIDE))
            display = d.display == D_INLINE ? D_INLINE : d.display == D_LISTITEM ? D_LISTITEM : D_BLOCK;
    }
    if ((d.set & S_HIDDEN) && d.hidden) display = D_NONE;

    switch (t) {
    case T_BR: if (display == D_NONE) return; flush_line(nline ? 0 : web_font_h(font_of(parent)) + 1); return;
    case T_WBR: return;
    case T_HR:
        if (display == D_NONE || parent->hide) return;
        block_break(6);
        {   witem_t *it = new_item(); int l = left_edge(), r = right_edge();
            cy += pend_v; pend_v = 0;
            if (it) { web_memset(it, 0, sizeof *it); it->kind = WI_RECT; it->color = WC_BORDER; it->x = (int16_t)l; it->w = (uint16_t)(r > l ? r - l : 1); it->y = cy; it->h = 1; }
            cy += 1; pend_v = 6; }
        return;
    case T_BASE: if ((v = attr("href")) != 0) web_strcpy(pg->base, v, sizeof pg->base); return;
    case T_META:
        if (cs_fixed) return;
        if ((v = attr("charset")) != 0) cs = cs_of(v);
        else if ((v = attr("http-equiv")) != 0 && web_strieq(v, "content-type") && (v = attr("content")) != 0) {
            while (*v && !web_strnieq(v, "charset=", 8)) ++v;
            if (*v) cs = cs_of(v + 8);
        }
        return;
    case T_LINK:
        if ((v = attr("rel")) != 0 && (web_strieq(v, "stylesheet") || web_strnieq(v, "stylesheet ", 11)) && (v = attr("href")) != 0 && *v &&
            pg->ncss < WEB_CSS_LINKS) {
            const char *m = attr("media");
            uint32_t n = web_strlen(v) + 1u;
            if (m && (web_strnieq(m, "print", 5) || web_strnieq(m, "speech", 6))) return;
            if (pg->nstr + n > pg->maxstr) return;
            pg->css[pg->ncss++] = pg->nstr;
            web_memcpy(pg->str + pg->nstr, v, n); pg->nstr += n;
        }
        return;
    case T_IMG: {
        const char *alt = attr("alt"), *src = 0;
        int aw = attr_int("width", -1), ah = attr_int("height", -1), idx = -1, w, h;
        uint32_t hash = 0;
        pg->images++;
        if (parent->hide || display == D_NONE) return;
        /* lazy-loading pages keep the real address in data-src */
        if (!src) src = attr("data-src");
        if (!src) src = attr("data-lazy-src");
        if (!src) src = attr("data-original");
        if (!src) src = attr("src");
        if ((!src || !*src || web_strnieq(src, "data:", 5)) && (v = attr("srcset")) != 0 && *v) {
            static char first[256]; unsigned k = 0;
            while (*v == ' ') ++v;
            while (v[k] && v[k] != ' ' && v[k] != ',' && k + 1u < sizeof first) { first[k] = v[k]; ++k; }
            first[k] = 0; src = first;
        }
        if (src && *src && !web_strnieq(src, "data:", 5)) {
            uint32_t n = web_strlen(src) + 1u, k;
            hash = web_img_hash(src);
            for (k = 0; k < pg->nimgs && pg->imgs[k].hash != hash; ++k) {}
            if (k == pg->nimgs && pg->nimgs < WEB_IMG_MAX && pg->nstr + n <= pg->maxstr) {
                pg->imgs[k].src = pg->nstr; pg->imgs[k].hash = hash; pg->imgs[k].w = (int16_t)aw; pg->imgs[k].h = (int16_t)ah;
                web_memcpy(pg->str + pg->nstr, src, n); pg->nstr += n; pg->nimgs++;
            }
            for (k = 0; k < pg->nimgtab; ++k) if (pg->imgtab[k].hash == hash) { idx = (int)k; break; }
            if (idx < 0 && pg->imgtab && pg->nimgtab < pg->maximgtab) {
                wimgref_t *r = &pg->imgtab[pg->nimgtab];
                web_memset(r, 0, sizeof *r); r->hash = hash; r->state = WIS_IDLE;
                idx = (int)pg->nimgtab++;
            }
        }
        if (aw == 0 || ah == 0 || (aw == 1 && ah == 1)) return;          /* tracking pixels */
        w = aw; h = ah;
        if (idx >= 0 && pg->imgtab[idx].state == WIS_OK) { w = pg->imgtab[idx].w; h = pg->imgtab[idx].h; }
        else if (aw > 0 && ah <= 0) h = -1;
        else if (ah > 0 && aw <= 0) w = -1;
        if (w > 0 && h > 0) {
            int maxw = right_edge() - left_edge();
            witem_t *it;
            if (w > maxw) { h = (int)((int32_t)h * maxw / w); w = maxw; }
            if (h > 4000) h = 4000;
            if (h < 1) h = 1;
            if (!(idx >= 0 && pg->imgtab[idx].state == WIS_OK) && !pg->img_on && (w < 24 || h < 12) && alt && *alt) goto alt_text;
            if (nline && lx + w > right_edge()) flush_line(0);
            if (pend_space && nline) { lx += 4; pend_space = 0; }
            it = line_add(WI_IMAGE);
            it->x = (int16_t)lx; it->w = (uint16_t)w; it->h = (uint16_t)h; it->link = parent->link;
            it->text = idx >= 0 ? (uint32_t)idx + 1u : 0u; it->pad = (uint16_t)(idx + 1);
            it->color = WC_BORDER;
            lx += w;
            /* the alt text inside an empty box, when it fits */
            if (!(idx >= 0 && pg->imgtab[idx].state == WIS_OK) && alt && *alt && w >= 40 && h >= 16) {
                int bx = it->x;
                uint16_t g[48]; unsigned nn = 0; int tw = 0; const char *q = alt;
                while (*q && nn < 48u) {
                    uint16_t gg = web_glyph_of(web_utf8_next(&q));
                    if (gg >= 0xfff0u) continue;
                    if (tw + web_glyph_adv(WF_SMALL, gg) > w - 6) break;
                    tw += web_glyph_adv(WF_SMALL, gg); g[nn++] = gg;
                }
                if (nn && pg->nglyphs + nn <= pg->maxglyphs) {
                    witem_t *t2 = line_add(WI_TEXT);
                    t2->font = WF_SMALL; t2->color = WC_GREY; t2->x = (int16_t)(bx + 3);
                    t2->w = (uint16_t)tw; t2->h = (uint16_t)web_font_h(WF_SMALL); t2->flags = MARKER;
                    t2->text = pg->nglyphs; t2->len = (uint16_t)nn; t2->pad = (uint16_t)(idx + 1); t2->link = parent->link;
                    web_memcpy(pg->glyphs + pg->nglyphs, g, nn * 2u); pg->nglyphs += nn;
                }
            }
            return;
        }
        if (pg->img_on && idx >= 0 && pg->imgtab[idx].state != WIS_FAIL) {
            /* size unknown until it arrives: a small box for now */
            witem_t *it;
            if (nline && lx + 20 > right_edge()) flush_line(0);
            it = line_add(WI_IMAGE);
            it->x = (int16_t)lx; it->w = 16; it->h = 16; it->link = parent->link; it->color = WC_BORDER;
            it->text = (uint32_t)idx + 1u; it->pad = (uint16_t)(idx + 1);
            lx += 18;
            return;
        }
    alt_text:
        if (alt && *alt) {
            frame_t *c = parent; uint8_t col = c->color; int16_t px = c->px; uint8_t it = c->italic;
            c->px = (int16_t)(c->px > 13 ? 13 : c->px); c->italic = 0;
            if (!c->link) c->color = WC_GREY;
            img_tag = (uint16_t)(idx + 1);
            text_cp('[');
            while (*alt) text_cp(web_utf8_next(&alt));
            text_cp(']');
            word_end();
            img_tag = 0;
            c->color = col; c->px = px; c->italic = it;
            if (nline) pend_space = 1;
        } else if (parent->link || idx >= 0) {
            img_tag = (uint16_t)(idx + 1);
            if (!parent->link) { uint8_t col = parent->color; parent->color = WC_GREY; text_utf8("[IMG]"); word_end(); parent->color = col; }
            else { text_utf8("[IMG]"); word_end(); }
            img_tag = 0; pend_space = 1;
        }
        return; }
    case T_INPUT: {
        const char *ty = attr("type"), *val = attr("value");
        int w, h = 18;
        witem_t *it;
        if (parent->hide || display == D_NONE) return;
        if (ty && web_strieq(ty, "hidden")) return;
        if (ty && (web_strieq(ty, "checkbox") || web_strieq(ty, "radio"))) w = 12, h = 12;
        else if (ty && (web_strieq(ty, "submit") || web_strieq(ty, "button") || web_strieq(ty, "reset") || web_strieq(ty, "image"))) {
            if (!val) val = web_strieq(ty, "reset") ? "Reset" : "Submit";
            w = web_utf8_w(WF_NORMAL, val) + 16;
        } else { w = attr_int("size", 20) * 7; if (w > 300) w = 300; if (w < 40) w = 40; val = attr("value"); if (!val) val = attr("placeholder"); }
        if (w > right_edge() - left_edge()) w = right_edge() - left_edge();
        if (nline && lx + 4 + w > right_edge()) flush_line(0);
        it = line_add(WI_FRAME);
        it->x = (int16_t)(lx + (nline > 1u ? 4 : 0)); it->w = (uint16_t)w; it->h = (uint16_t)h; it->color = WC_DARK;
        lx = it->x + w + 4;
        if (val && *val && h > 12) {
            int bx = it->x;
            uint16_t g[40]; unsigned n = 0; int tw = 0; const char *q = val;
            uint8_t col = ty && (web_strieq(ty, "submit") || web_strieq(ty, "button")) ? WC_BLACK : WC_GREY;
            while (*q && n < 40u) {
                uint16_t gg = web_glyph_of(web_utf8_next(&q));
                if (gg >= 0xfff0u) continue;
                if (tw + web_glyph_adv(WF_NORMAL, gg) > w - 8) break;
                tw += web_glyph_adv(WF_NORMAL, gg); g[n++] = gg;
            }
            if (n && pg->nglyphs + n <= pg->maxglyphs) {
                witem_t *t2 = line_add(WI_TEXT);
                t2->font = WF_NORMAL; t2->color = col; t2->x = (int16_t)(bx + 4); t2->w = (uint16_t)tw;
                t2->h = (uint16_t)web_font_h(WF_NORMAL); t2->text = pg->nglyphs; t2->len = (uint16_t)n; t2->flags = MARKER;
                web_memcpy(pg->glyphs + pg->nglyphs, g, n * 2u); pg->nglyphs += n;
            }
        }
        pend_space = 0;
        return; }
    case T_SELECT: case T_TEXTAREA:
        if (!parent->hide && display != D_NONE) {
            int w = t == T_TEXTAREA ? attr_int("cols", 30) * 7 : 120, h = t == T_TEXTAREA ? attr_int("rows", 3) * 15 : 18;
            witem_t *it;
            if (w > right_edge() - left_edge()) w = right_edge() - left_edge();
            if (h > 200) h = 200;
            if (nline && lx + 4 + w > right_edge()) flush_line(0);
            it = line_add(WI_FRAME); it->x = (int16_t)(lx + (nline > 1u ? 4 : 0)); it->w = (uint16_t)w; it->h = (uint16_t)h; it->color = WC_DARK;
            lx = it->x + w + 4;
        }
        break;
    default: break;
    }
    if (prop & P_VOID) return;

    if (display == D_NONE || parent->hide) {
        f = push(t);
        if (f) { f->hide = 1; est[sp - 1u] = el; }
        return;
    }
    block = display != D_INLINE;
    /* table structure */
    if ((t == T_TR || t == T_TD || t == T_TH) && ntab && in_scope(T_TABLE, stop_tr + 1) > 0) {
        tctx_t *tc = &tctx[ntab - 1u];
        bg = bg_of(&d, parent);
        if (t == T_TR) {
            row_open(tc, bg);
            f = push(t); if (!f) return;
            est[sp - 1u] = el; f->table = 1;
            apply_delta(f, parent, &d, 0);
            if (bg >= 0) f->bgc = (uint8_t)bg;
            if ((v = attr("align")) != 0) f->align = web_strieq(v, "center") ? 1u : web_strieq(v, "right") ? 2u : 0u;
            return;
        }
        if (!tc->in_row) row_open(tc, -1);
        {   int span = attr_int("colspan", 1), c = tc->col, x, w, k;
            if (span < 1) span = 1;
            if (c >= tc->ncols) c = tc->ncols - 1;
            if (c + span > tc->ncols) span = tc->ncols - c;
            x = tc->colx[c]; w = 0;
            for (k = 0; k < span; ++k) w += tc->colw[c + k] + (k ? tc->space : 0);
            tc->col = (uint8_t)(tc->col + span);
            f = push(t); if (!f) return;
            est[sp - 1u] = el; f->table = 1; f->block = 1;
            f->list = 0;
            f->left = (int16_t)(x + tc->pad - 8);
            f->right = (int16_t)(page_w - 8 - (x + w - tc->pad));
            f->align = (uint8_t)(t == T_TH ? 1u : f->align);
            if (t == T_TH) f->bold = 1;
            if ((v = attr("align")) != 0) f->align = web_strieq(v, "center") ? 1u : web_strieq(v, "right") ? 2u : 0u;
            apply_delta(f, parent, &d, 0);
            if (tc->ncell < TMAXC) {
                tc->cell_x[tc->ncell] = (int16_t)x; tc->cell_w[tc->ncell] = (int16_t)w; tc->cell_bg[tc->ncell] = -1;
                if (bg >= 0) {
                    witem_t *it = new_item();
                    if (it) { web_memset(it, 0, sizeof *it); it->kind = WI_RECT; it->color = (uint8_t)bg; it->x = (int16_t)x; it->w = (uint16_t)w;
                        tc->cell_bg[tc->ncell] = (int32_t)(it - pg->items); }
                    f->bgc = (uint8_t)bg;
                }
                tc->ncell++;
            }
            flush_line(0);
            cy = tc->row_top + tc->pad; pend_v = 0; nline = 0;
            lx = line_left = left_edge(); first_block = 1;
            return;
        }
    }
    if (t == T_TABLE && ntab < TNEST) {
        tctx_t *tc = &tctx[ntab];
        int avail, fixed = 0, l;
        block_break(6);
        flush_line(0);
        cy += pend_v; pend_v = 0;
        l = left_edge(); avail = right_edge() - l;
        tc->border = (uint8_t)((d.set & S_BORDER) ? d.border : 0);
        tc->pad = (uint8_t)attr_int("cellpadding", 3); if (tc->pad > 12) tc->pad = 12;
        tc->space = (uint8_t)attr_int("cellspacing", 2); if (tc->space > 12) tc->space = 12;
        if (tc->border && tc->pad < 2) tc->pad = 2;
        if (d.set & S_WIDTH) { fixed = d.width < 0 ? -d.width * avail / 100 : d.width; if (fixed > avail) fixed = avail; }
        table_measure(tc, avail, fixed);
        {   int k, x, total = tc->space;
            for (k = 0; k < tc->ncols; ++k) total += tc->colw[k] + tc->space;
            x = l;
            if ((v = attr("align")) != 0 && web_strieq(v, "center")) x = l + (avail - total) / 2;
            else if (parent->align == 1u && total < avail) x = l + (avail - total) / 2;
            if (x < l) x = l;
            tc->x0 = (int16_t)x; tc->w = (int16_t)total;
            x += tc->space;
            for (k = 0; k < tc->ncols; ++k) { tc->colx[k] = (int16_t)x; x += tc->colw[k] + tc->space; }
        }
        tc->in_row = 0; tc->ncell = 0;
        ++ntab;
        f = push(t); if (!f) { --ntab; return; }
        est[sp - 1u] = el; f->table = 1; f->block = 1;
        apply_delta(f, parent, &d, 0);
        f->align = 0;
        bg = bg_of(&d, parent);
        if (bg >= 0) {
            witem_t *it = new_item();
            if (it) { web_memset(it, 0, sizeof *it); it->kind = WI_RECT; it->color = (uint8_t)bg; it->x = tc->x0; it->w = (uint16_t)tc->w; it->y = cy;
                f->bg_item = (int32_t)(it - pg->items); }
            f->bgc = (uint8_t)bg;
        }
        return;
    }

    if (block) {
        int vm = 0;
        if (t == T_P || t == T_UL || t == T_OL || t == T_DL || t == T_BLOCKQUOTE || t == T_PRE || t == T_FIGURE) vm = 8;
        else if (t == T_H1) vm = 14; else if (t >= T_H2 && t <= T_H6) vm = 10;
        else if (t == T_DT || t == T_CAPTION) vm = 2;
        if ((t == T_UL || t == T_OL) && list_depth()) vm = 0;
        block_break(vm);
    }
    f = push(t);
    if (!f) return;
    est[sp - 1u] = el;
    f->block = (uint8_t)block;
    if (prop & P_HIDE) f->hide = 1;
    v = attr("align");
    if (v && block) f->align = web_strieq(v, "center") ? 1u : web_strieq(v, "right") ? 2u : web_strieq(v, "left") ? 0u : f->align;
    switch (t) {
    case T_B: case T_STRONG: case T_DT: case T_SUMMARY: case T_LEGEND: f->bold = 1; break;
    case T_I: case T_EM: case T_CITE: case T_DFN: case T_VAR: case T_ADDRESS: f->italic = 1; break;
    case T_CODE: case T_KBD: case T_SAMP: case T_TT: f->mono = 1; break;
    case T_PRE: case T_XMP: case T_LISTING: case T_PLAINTEXT: f->mono = 1; f->pre = 1; pre_nl = 1; break;
    case T_SMALL: case T_SUB: case T_SUP: f->px = (int16_t)(f->px * 83 / 100); break;
    case T_BIG: f->px = (int16_t)(f->px * 6 / 5); break;
    case T_U: case T_INS: f->deco = 1; break;
    case T_S: case T_STRIKE: case T_DEL: f->deco = 2; break;
    case T_H1: f->px = 32; f->bold = 1; break;
    case T_H2: f->px = 24; f->bold = 1; break;
    case T_H3: f->px = 18; f->bold = 1; break;
    case T_H4: f->px = 16; f->bold = 1; break;
    case T_H5: f->px = 13; f->bold = 1; break;
    case T_H6: f->px = 11; f->bold = 1; break;
    case T_CENTER: f->align = 1; break;
    case T_CAPTION: f->align = 1; f->bold = 1; break;
    case T_BLOCKQUOTE: f->left = (int16_t)(f->left + 24); f->right = (int16_t)(f->right + 16); break;
    case T_DD: f->left = (int16_t)(f->left + 24); break;
    case T_UL: case T_MENU: f->left = (int16_t)(f->left + 22); f->list = 1; f->list_n = 0; break;
    case T_OL: f->left = (int16_t)(f->left + 26); f->list = 2; f->list_n = (uint16_t)(attr_int("start", 1) - 1); break;
    case T_A:
        f->link = 0;
        if ((v = attr("href")) != 0 && *v && !web_strnieq(v, "javascript:", 11)) { f->link = add_link(v); f->color = WC_LINK; f->deco = 1; }
        break;
    case T_Q: text_cp(0x201e); break;
    default: break;
    }
    apply_delta(f, parent, &d, block);
    if (t == T_A && !f->link) { f->color = parent->color; f->deco = parent->deco; }
    bg = bg_of(&d, parent);
    if (bg >= 0) {
        if (t == T_BODY || t == T_HTML) { pg->bg = (uint8_t)bg; f->bgc = (uint8_t)bg; st[0].bgc = (uint8_t)bg; }
        else if (block) {
            witem_t *it;
            cy += pend_v; pend_v = 0;
            it = new_item();
            if (it) { int l = left_edge() - 4, r = right_edge() + 4;
                web_memset(it, 0, sizeof *it); it->kind = WI_RECT; it->color = (uint8_t)bg; it->x = (int16_t)(l < 0 ? 0 : l);
                it->w = (uint16_t)(r - it->x); it->y = cy; it->h = 0; f->bg_item = (int32_t)(it - pg->items); }
            cy += 2;
            f->bgc = (uint8_t)bg;
        }
    }
    if (t == T_BODY && (d.set & S_COLOR)) st[0].color = f->color;
    if (display == D_LISTITEM && !f->list_none) {
        frame_t *l = sp >= 2u ? &st[sp - 2u] : 0; witem_t *it;
        unsigned dd = list_depth();
        lx = line_left = left_edge();
        if (l && l->list == 2u) {
            char num[8]; unsigned n = ++l->list_n, k = 0, q; uint16_t g[8]; int w;
            char tmp[6]; unsigned tl = 0;
            do { tmp[tl++] = (char)('0' + n % 10u); n /= 10u; } while (n && tl < 5u);
            while (tl) num[k++] = tmp[--tl];
            num[k++] = '.'; num[k] = 0;
            for (q = 0; q < k; ++q) g[q] = web_glyph_of((uint8_t)num[q]);
            w = web_text_w(WF_NORMAL, g, k);
            if (pg->nglyphs + k <= pg->maxglyphs) {
                it = line_add(WI_TEXT); it->flags = MARKER; it->font = WF_NORMAL; it->color = f->color;
                it->x = (int16_t)(left_edge() - w - 6); it->w = (uint16_t)w; it->h = (uint16_t)web_font_h(WF_NORMAL);
                it->text = pg->nglyphs; it->len = (uint16_t)k;
                web_memcpy(pg->glyphs + pg->nglyphs, g, k * 2u); pg->nglyphs += k;
            }
        } else if (!l || l->list) {
            it = line_add(WI_BULLET); it->flags = MARKER; it->color = f->color;
            it->x = (int16_t)(left_edge() - 12); it->w = 5; it->h = 5;
            if (dd >= 2u) it->kind = WI_FRAME;
        }
    }
}
static void close_tag(unsigned t)
{
    static const unsigned none[] = {0};
    static const unsigned stop_block[] = {T_TABLE, T_TD, T_TH, 0};
    int idx;
    if (t == T_BR) { open_tag(T_BR); return; }
    if (t == T_P && in_scope(T_P, stop_block) < 0) { block_break(8); return; }   /* </p> without <p> */
    if (t == T_TR) idx = in_scope(t, stop_block);
    else idx = in_scope(t, (t == T_TD || t == T_TH) ? stop_block + 1 : t == T_TABLE ? none : none);
    if (idx <= 0) return;
    if (t == T_Q) { word_end(); text_cp(0x201d); }
    pop_to(idx);
}
/* --- tokenizer ------------------------------------------------------------------------ */
static uint32_t skip_raw(const uint8_t *s, uint32_t len, uint32_t i, const char *name)
{
    uint32_t n = web_strlen(name);
    for (; i + 2u + n <= len; ++i)
        if (s[i] == '<' && s[i + 1] == '/' && web_strnieq((const char *)s + i + 2, name, n)) return i;
    return len;
}
static void raw_title(const uint8_t *s, uint32_t a, uint32_t b)
{
    unsigned at = 0; int sp_pend = 0; uint32_t i = a;
    while (i < b) {
        uint32_t c = s[i] == '&' ? entity(s, b, &i) : src_cp(s, b, &i);
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') { if (at) sp_pend = 1; continue; }
        if (sp_pend) { at = put_utf8(pg->title, at, sizeof pg->title, ' '); sp_pend = 0; }
        at = put_utf8(pg->title, at, sizeof pg->title, c);
    }
}
static uint32_t parse_tag(const uint8_t *s, uint32_t len, uint32_t i)
{
    char name[16]; unsigned n = 0, t; int end = 0, selfclose = 0;
    uint32_t a = 0;
    ++i;                                       /* '<' */
    if (i < len && s[i] == '/') { end = 1; ++i; }
    while (i < len && n < 15u && (((s[i] | 32u) >= 'a' && (s[i] | 32u) <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-' || s[i] == ':'))
        name[n++] = (char)s[i++];
    name[n] = 0;
    while (i < len && (((s[i] | 32u) >= 'a' && (s[i] | 32u) <= 'z') || s[i] == '-' || s[i] == ':' || (s[i] >= '0' && s[i] <= '9'))) ++i;   /* long name */
    nattr = 0;
    /* attributes */
    while (i < len && s[i] != '>') {
        uint32_t ns, ne; char q;
        if (s[i] == '/' ) { if (i + 1u < len && s[i + 1] == '>') selfclose = 1; ++i; continue; }
        if (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t' || s[i] == '\f') { ++i; continue; }
        ns = i;
        while (i < len && s[i] != '=' && s[i] != '>' && s[i] != ' ' && s[i] != '\n' && s[i] != '\t' && s[i] != '\r' && !(s[i] == '/' && i + 1u < len && s[i + 1] == '>')) ++i;
        ne = i;
        while (i < len && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
        if (nattr < ATTR_MAX && a + (ne - ns) + 2u < ATTR_BUF && ne > ns && ne - ns < 32u) {
            unsigned k;
            attr_n[nattr] = attr_buf + a;
            for (k = 0; k < ne - ns; ++k) attr_buf[a++] = (char)s[ns + k];
            attr_buf[a++] = 0;
            attr_v[nattr] = attr_buf + a - 1u;          /* "" until a value comes */
            ++nattr;
        } else if (ne > ns) { if (i < len && s[i] == '=') { ++i; /* value skipped below */ } }
        if (i < len && s[i] == '=') {
            uint32_t vs, ve, j; unsigned at;
            ++i;
            while (i < len && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
            q = (i < len && (s[i] == '"' || s[i] == '\'')) ? (char)s[i] : 0;
            if (q) ++i;
            vs = i;
            if (q) { while (i < len && s[i] != (uint8_t)q) ++i; }
            else { while (i < len && s[i] != ' ' && s[i] != '>' && s[i] != '\n' && s[i] != '\t' && s[i] != '\r') ++i; }
            ve = i;
            if (q && i < len) ++i;
            if (nattr && attr_v[nattr - 1u] == attr_buf + a - 1u && a < ATTR_BUF - 8u) {
                /* decode the value (entities, charset) into UTF-8 */
                at = 0; attr_v[nattr - 1u] = attr_buf + a;
                for (j = vs; j < ve && a + at + 5u < ATTR_BUF;) {
                    uint32_t c = s[j] == '&' ? entity(s, ve, &j) : src_cp(s, ve, &j);
                    if (c == '\n' || c == '\r' || c == '\t') { if (q) continue; }
                    at = put_utf8(attr_buf + a, at, ATTR_BUF - a, c);
                }
                attr_buf[a + at] = 0;
                a += at + 1u;
            }
        }
    }
    if (i < len) ++i;                           /* '>' */
    if (!n) return i;
    t = tag_id(name);
    if (!t) return i;
    if (end) { close_tag(t); return i; }
    if (t == T_TITLE) {
        uint32_t e = skip_raw(s, len, i, "title");
        if (!pg->title[0]) raw_title(s, i, e);
        while (e < len && s[e] != '>') ++e;
        return e < len ? e + 1u : len;
    }
    src_pos = i;
    if (tag_prop(t) & P_RAW) {
        uint32_t e = skip_raw(s, len, i, name);
        if (t == T_TEXTAREA) { open_tag(t); close_tag(t); }
        if (t == T_STYLE) {
            const char *m = attr("media");
            if (!m || !(web_strnieq(m, "print", 5) || web_strnieq(m, "speech", 6))) css_parse((const char *)s + i, e - i);
        }
        while (e < len && s[e] != '>') ++e;
        return e < len ? e + 1u : len;
    }
    src_pos = i;
    if (t == T_PLAINTEXT) { open_tag(t); return i; }
    open_tag(t);
    if (selfclose && !(tag_prop(t) & P_VOID) && (t == T_A || t == T_DIV || t == T_SPAN || t == T_P)) close_tag(t);
    return i;
}

int web_page_init(wpage_t *p, void *mem, uint32_t bytes)
{
    uint8_t *m = (uint8_t *)(((uintptr_t)mem + 3u) & ~(uintptr_t)3u);
    uint32_t b = bytes - 4u;
    web_memset(p, 0, sizeof *p);
    if (bytes < 65536u) return 0;
    p->maxitems = b / 2u / sizeof(witem_t);
    p->items = (witem_t *)(void *)m; m += p->maxitems * sizeof(witem_t);
    p->maxglyphs = (b * 3u / 10u / 2u) & ~3u;
    p->glyphs = (uint16_t *)(void *)m; m += p->maxglyphs * 2u;
    p->maxlinks = b / 25u / sizeof(wlink_t);
    p->links = (wlink_t *)(void *)m; m += p->maxlinks * sizeof(wlink_t);
    p->maxstr = b - p->maxitems * sizeof(witem_t) - p->maxglyphs * 2u - p->maxlinks * sizeof(wlink_t) - 4u;
    p->str = (char *)m;
    return 1;
}

static void *css_mem; static uint32_t css_bytes;
void web_css_memory(void *mem, uint32_t bytes) { css_mem = mem; css_bytes = bytes; }
static unsigned tag_lookup_fn(const char *n) { return tag_id(n); }
void web_layout(wpage_t *p, const uint8_t *s, uint32_t len, int16_t width, const char *charset, int plain,
                const char *css, uint32_t css_len)
{
    uint32_t i = 0;
    pg = p; page_w = width;
    src_s = s; src_n = len; src_pos = 0;
    p->bg = WC_WHITE; p->ncss = 0; p->nimgs = 0; img_tag = 0;
    css_reset(css_mem, css_bytes, width);
    css_set_tag_lookup(tag_lookup_fn);
    if (css && css_len && !plain) css_parse(css, css_len);
    ntab = 0;
    p->nitems = p->nglyphs = p->nlinks = p->nstr = 0; p->truncated = 0; p->images = 0;
    p->title[0] = 0; p->base[0] = 0; p->width = width;
    cs = charset ? cs_of(charset) : CS_UTF8;
    cs_fixed = charset != 0;
    if (!charset) {
        /* <meta charset> in the first 2 KB decides before any text is read */
        uint32_t k, lim = len < 2048u ? len : 2048u;
        for (k = 0; k + 8u < lim; ++k)
            if ((s[k] | 32u) == 'c' && web_strnieq((const char *)s + k, "charset=", 8)) {
                uint32_t q = k + 8u; while (q < lim && (s[q] == '"' || s[q] == '\'')) ++q;
                cs = cs_of((const char *)s + q); break; }
    }
    if (len >= 3u && s[0] == 0xef && s[1] == 0xbb && s[2] == 0xbf) { i = 3; cs = CS_UTF8; }
    web_memset(st, 0, sizeof st[0]);
    web_memset(est, 0, sizeof est[0]);
    st[0].color = WC_BLACK; st[0].bgc = WC_WHITE; st[0].px = 16; st[0].bg_item = -1; sp = 1;
    nline = 0; nword = 0; cy = 6; pend_v = 0; pend_space = 0; pend_gap = 0; first_block = 1;
    lx = line_left = left_edge();
    if (plain) { st[0].pre = 1; st[0].mono = 1; }
    while (i < len) {
        uint8_t c = s[i];
        if (plain) { text_cp(src_cp(s, len, &i)); continue; }
        if (c == '<' && i + 1u < len) {
            uint8_t d = s[i + 1];
            if (d == '!') {
                if (i + 3u < len && s[i + 2] == '-' && s[i + 3] == '-') {
                    uint32_t j = i + 4u;
                    while (j + 2u < len && !(s[j] == '-' && s[j + 1] == '-' && s[j + 2] == '>')) ++j;
                    i = j + 3u < len ? j + 3u : len;
                } else if (i + 8u < len && web_strnieq((const char *)s + i + 2, "[CDATA[", 7)) {
                    uint32_t j = i + 9u;
                    while (j + 2u < len && !(s[j] == ']' && s[j + 1] == ']' && s[j + 2] == '>')) ++j;
                    i = j + 3u < len ? j + 3u : len;
                } else { while (i < len && s[i] != '>') ++i; ++i; }
                continue;
            }
            if (d == '?') { while (i < len && s[i] != '>') ++i; ++i; continue; }
            if ((d | 32u) >= 'a' && (d | 32u) <= 'z') { i = parse_tag(s, len, i); continue; }
            if (d == '/' && i + 2u < len && (s[i + 2] | 32u) >= 'a' && (s[i + 2] | 32u) <= 'z') { i = parse_tag(s, len, i); continue; }
        }
        if (c == '&') { text_cp(entity(s, len, &i)); continue; }
        text_cp(src_cp(s, len, &i));
        if (p->truncated) break;
    }
    word_end();
    while (sp > 1u) close_frame();
    flush_line(0);
    p->height = cy + pend_v + 16;
}

const char *web_link(const wpage_t *p, uint16_t link)
{
    if (!link || link > p->nlinks) return 0;
    return p->str + p->links[link - 1u].href;
}
int32_t web_item_at(const wpage_t *p, int x, int32_t y)
{
    /* cells of a table go back up the page, so look at everything; a link wins */
    uint32_t i; int32_t any = -1;
    for (i = 0; i < p->nitems; ++i) {
        const witem_t *it = &p->items[i];
        if (x >= it->x && x < it->x + (int)it->w && y >= it->y && y < it->y + (int32_t)it->h) {
            if (it->link) return (int32_t)i;
            if (it->kind == WI_TEXT || it->kind == WI_IMAGE) any = (int32_t)i;
        }
    }
    return any;
}

uint32_t web_img_hash(const char *src)
{
    uint32_t h = 2166136261u;
    while (*src) { h ^= (uint8_t)*src++; h *= 16777619u; }
    return h ? h : 1u;
}
