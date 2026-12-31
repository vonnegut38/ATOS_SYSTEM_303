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

/* --- layout state -------------------------------------------------------------- */
#define F_BOLD 1u
#define F_ITALIC 2u
#define F_MONO 4u
#define F_SMALL 8u
#define F_H1 16u
#define F_H2 32u
#define F_UNDER 64u
#define F_STRIKE 128u
typedef struct {
    uint8_t tag, style, color, align;     /* align 0 left 1 center 2 right */
    uint8_t pre, hide, list, cells;       /* list: 0 none 1 ul 2 ol; cells: td seen in this tr */
    int16_t left, right;                  /* indents */
    uint16_t link, list_n;
} frame_t;
#define STACK 64u
static frame_t st[STACK];
static unsigned sp;                       /* st[sp-1] = current */

#define LINE_MAX 200u
static witem_t line[LINE_MAX];
static unsigned nline;
static int lx;                            /* next x on the line (absolute) */
static int line_left;                     /* x where this line started */
static int32_t cy;                        /* top of the next line */
static int pend_v;                        /* vertical space owed before the next line */
static int pend_space;                    /* a collapsed space is owed */
static int pend_gap;                      /* table cell gap (px) */
static int first_block;
static int pre_nl;                       /* a newline right after <pre> is not shown */
static wpage_t *pg;
static int16_t page_w;
#define MARKER 0x80u                      /* item flag: absolute x (list marker) */

static frame_t *cur(void) { return &st[sp - 1u]; }
static unsigned font_of(uint8_t s)
{
    if (s & F_MONO) return WF_MONO;
    if (s & F_H1) return WF_H1;
    if (s & F_H2) return WF_H2;
    if (s & F_BOLD) return WF_BOLD;
    if (s & F_ITALIC) return WF_ITALIC;
    if (s & F_SMALL) return WF_SMALL;
    return WF_NORMAL;
}
static int left_edge(void) { return 8 + cur()->left; }
static int right_edge(void) { return page_w - 8 - cur()->right; }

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
    unsigned font = font_of(f->style);
    uint8_t flags = (uint8_t)(((f->style & F_UNDER) || f->link ? WF_UNDERLINE : 0) | (f->style & F_STRIKE ? WF_STRIKE : 0));
    uint8_t color = f->link ? WC_LINK : f->color;
    uint16_t sp_g = web_glyph_of(' ');
    int spw = (pend_space && nline) ? web_glyph_adv(font, sp_g) : 0;
    witem_t *last = nline ? &line[nline - 1u] : 0;
    if (pend_gap && nline) spw = pend_gap;
    if (nline && lx + spw + w > right_edge()) { flush_line(0); spw = 0; }
    if (pg->nglyphs + n + 1u > pg->maxglyphs) { pg->truncated = 1; return; }
    if (last && nline && last->kind == WI_TEXT && last->font == font && last->color == color && last->flags == flags &&
        last->link == f->link && last->text + last->len == pg->nglyphs && !pend_gap && last->len + n + 1u < 0xffffu) {
        if (spw) { pg->glyphs[pg->nglyphs++] = sp_g; last->len++; }
        web_memcpy(pg->glyphs + pg->nglyphs, g, n * 2u);
        pg->nglyphs += n; last->len = (uint16_t)(last->len + n); last->w = (uint16_t)(last->w + spw + w);
    } else {
        witem_t *it = line_add(WI_TEXT);
        it->font = (uint8_t)font; it->color = color; it->flags = flags; it->link = f->link;
        it->x = (int16_t)(lx + spw); it->w = (uint16_t)w; it->h = (uint16_t)web_font_h(font);
        it->text = pg->nglyphs; it->len = (uint16_t)n;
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
    font = font_of(cur()->style);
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
        if (cp == '\n') { word_end(); flush_line(web_font_h(font_of(f->style)) + 1); return; }
        if (cp == '\t') { unsigned k; for (k = 0; k < 4u; ++k) text_cp(' '); return; }
        if (cp == ' ' || cp == 0xa0) {      /* pre: spaces are glyphs, a line can break there */
            word_end();
            {   uint16_t g = web_glyph_of(' '); unsigned fn = font_of(f->style);
                put_glyphs(&g, 1, web_glyph_adv(fn, g)); }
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

/* --- attributes ------------------------------------------------------------------------ */
#define ATTR_MAX 16u
#define ATTR_BUF 2048u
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
static void close_frame(void)
{
    frame_t *f = cur();
    unsigned t = f->tag;
    word_end();
    if (sp <= 1u) return;
    if (tag_prop(t) & P_BLOCK) {
        int v = 0;
        if (t == T_P || t == T_UL || t == T_OL || t == T_DL || t == T_BLOCKQUOTE || t == T_PRE || t == T_TABLE || t == T_FORM || t == T_FIGURE) v = 8;
        else if (t >= T_H1 && t <= T_H6) v = 6;
        else if (t == T_TR) v = 2;
        block_break(v);
        --sp;
        if (!nline) { lx = line_left = left_edge(); }
    } else {
        --sp;
        if (t == T_TD || t == T_TH) pend_gap = 16;
    }
}
static void pop_to(int idx) { while ((int)sp > idx && sp > 1u) close_frame(); }
/* HTML5 "in head": anything that does not belong in <head> closes it */
static void close_head(void)
{
    unsigned i;
    for (i = sp; i > 1u; --i) if (st[i - 1u].tag == T_HEAD) { pop_to((int)i - 1); return; }
}
static frame_t *push(unsigned tag)
{
    frame_t *f;
    if (sp >= STACK) return 0;
    st[sp] = st[sp - 1u];
    f = &st[sp++];
    f->tag = (uint8_t)tag; f->cells = 0;
    return f;
}
static unsigned list_depth(void)
{ unsigned i, d = 0; for (i = 0; i < sp; ++i) if (st[i].tag == T_UL || st[i].tag == T_OL) ++d; return d; }
static void open_tag(unsigned t)
{
    static const unsigned stop_p[] = {T_DIV, T_TD, T_TH, T_LI, T_BLOCKQUOTE, T_TABLE, T_BUTTON, T_BODY, 0};
    static const unsigned stop_li[] = {T_UL, T_OL, T_MENU, 0};
    static const unsigned stop_td[] = {T_TR, T_TABLE, 0};
    static const unsigned stop_tr[] = {T_TABLE, 0};
    static const unsigned stop_dl[] = {T_DL, 0};
    static const unsigned stop_opt[] = {T_SELECT, T_DATALIST, 0};
    uint8_t prop = tag_prop(t);
    frame_t *f;
    const char *v;
    int idx;
    if (t != T_TITLE && t != T_META && t != T_LINK && t != T_STYLE && t != T_SCRIPT && t != T_BASE &&
        t != T_NOSCRIPT && t != T_TEMPLATE && t != T_HEAD && t != T_HTML) close_head();
    /* implied end tags */
    if (prop & P_BLOCK) { idx = in_scope(T_P, stop_p); if (idx > 0) pop_to(idx); }
    if (t == T_LI && (idx = in_scope(T_LI, stop_li)) > 0) pop_to(idx);
    if ((t == T_TD || t == T_TH || t == T_TR) && (idx = in_scope(T_TD, stop_td)) > 0) pop_to(idx);
    if ((t == T_TD || t == T_TH || t == T_TR) && (idx = in_scope(T_TH, stop_td)) > 0) pop_to(idx);
    if (t == T_TR && (idx = in_scope(T_TR, stop_tr)) > 0) pop_to(idx);
    if ((t == T_DT || t == T_DD) && ((idx = in_scope(T_DT, stop_dl)) > 0 || (idx = in_scope(T_DD, stop_dl)) > 0)) pop_to(idx);
    if (t == T_OPTION && (idx = in_scope(T_OPTION, stop_opt)) > 0) pop_to(idx);
    if (t == T_A && (idx = in_scope(T_A, stop_p + 7)) > 0) pop_to(idx);   /* no nested links */

    word_end();
    switch (t) {
    case T_BR: flush_line(nline ? 0 : web_font_h(font_of(cur()->style)) + 1); return;
    case T_WBR: return;
    case T_HR:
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
    case T_IMG: {
        const char *alt = attr("alt");
        frame_t *c = cur();
        pg->images++;
        if (c->hide) return;
        if (alt && *alt) {
            uint8_t sty = c->style, col = c->color;
            c->style = (uint8_t)((sty & ~(F_H1 | F_H2)) | F_SMALL);
            if (!c->link) c->color = WC_GREY;
            text_cp('[');
            while (*alt) text_cp(web_utf8_next(&alt));
            text_cp(']');
            word_end();
            c->style = sty; c->color = col;
            if (nline) pend_space = 1;
        } else if (c->link) { text_utf8("[IMG]"); word_end(); pend_space = 1; }
        return; }
    case T_INPUT: {
        const char *ty = attr("type"), *val = attr("value");
        int w, h = 18;
        witem_t *it;
        if (cur()->hide) return;
        if (ty && web_strieq(ty, "hidden")) return;
        if (ty && (web_strieq(ty, "checkbox") || web_strieq(ty, "radio"))) w = 12, h = 12;
        else if (ty && (web_strieq(ty, "submit") || web_strieq(ty, "button") || web_strieq(ty, "reset") || web_strieq(ty, "image"))) {
            if (!val) val = web_strieq(ty, "reset") ? "Reset" : "Submit";
            w = web_utf8_w(WF_NORMAL, val) + 16;
        } else { w = attr_int("size", 20) * 7; if (w > 300) w = 300; if (w < 40) w = 40; val = attr("value"); if (!val) val = attr("placeholder"); }
        if (nline && lx + 4 + w > right_edge()) flush_line(0);
        it = line_add(WI_FRAME);
        it->x = (int16_t)(lx + (nline > 1u ? 4 : 0)); it->w = (uint16_t)w; it->h = (uint16_t)h; it->color = WC_DARK;
        lx = it->x + w + 4;
        if (val && *val && h > 12) {
            /* the value as text inside the box: a run placed over it */
            int save = lx; frame_t *c = cur(); uint8_t s = c->style, col = c->color;
            lx = it->x + 4; c->style = 0; c->color = ty && (web_strieq(ty, "submit") || web_strieq(ty, "button")) ? WC_BLACK : WC_GREY;
            {   uint16_t g[40]; unsigned n = 0; int tw = 0; const char *q = val;
                while (*q && n < 40u) {
                    uint16_t gg = web_glyph_of(web_utf8_next(&q));
                    if (gg >= 0xfff0u) continue;
                    if (tw + web_glyph_adv(WF_NORMAL, gg) > w - 8) break;
                    tw += web_glyph_adv(WF_NORMAL, gg); g[n++] = gg;
                }
                if (n && pg->nglyphs + n <= pg->maxglyphs) {
                    witem_t *t2 = line_add(WI_TEXT);
                    t2->font = WF_NORMAL; t2->color = c->color; t2->x = (int16_t)lx; t2->w = (uint16_t)tw;
                    t2->h = (uint16_t)web_font_h(WF_NORMAL); t2->text = pg->nglyphs; t2->len = (uint16_t)n; t2->flags = MARKER;
                    web_memcpy(pg->glyphs + pg->nglyphs, g, n * 2u); pg->nglyphs += n;
                }
            }
            c->style = s; c->color = col; lx = save;
        }
        pend_space = 0;
        return; }
    case T_SELECT: case T_TEXTAREA: {
        int w = t == T_TEXTAREA ? attr_int("cols", 30) * 7 : 120, h = t == T_TEXTAREA ? attr_int("rows", 3) * 15 : 18;
        witem_t *it;
        if (w > right_edge() - left_edge()) w = right_edge() - left_edge();
        if (h > 200) h = 200;
        if (!cur()->hide) {
            if (nline && lx + 4 + w > right_edge()) flush_line(0);
            it = line_add(WI_FRAME); it->x = (int16_t)(lx + (nline > 1u ? 4 : 0)); it->w = (uint16_t)w; it->h = (uint16_t)h; it->color = WC_DARK;
            lx = it->x + w + 4;
        }
        break; }
    default: break;
    }
    if (prop & P_VOID) return;

    if (prop & P_BLOCK) {
        int v = 0;
        if (t == T_P || t == T_UL || t == T_OL || t == T_DL || t == T_BLOCKQUOTE || t == T_PRE || t == T_TABLE || t == T_FIGURE) v = 8;
        else if (t == T_H1) v = 14; else if (t >= T_H2 && t <= T_H6) v = 10;
        else if (t == T_TR || t == T_DT || t == T_CAPTION) v = 2;
        if ((t == T_UL || t == T_OL) && list_depth()) v = 0;
        block_break(v);
    }
    f = push(t);
    if (!f) return;
    if (prop & P_HIDE) f->hide = 1;
    v = attr("align");
    if (v && (prop & P_BLOCK)) f->align = web_strieq(v, "center") ? 1u : web_strieq(v, "right") ? 2u : 0u;
    switch (t) {
    case T_B: case T_STRONG: case T_DT: case T_SUMMARY: case T_LEGEND: f->style |= F_BOLD; break;
    case T_I: case T_EM: case T_CITE: case T_DFN: case T_VAR: case T_ADDRESS: f->style |= F_ITALIC; break;
    case T_CODE: case T_KBD: case T_SAMP: case T_TT: f->style |= F_MONO; break;
    case T_PRE: case T_XMP: case T_LISTING: case T_PLAINTEXT: f->style |= F_MONO; f->pre = 1; pre_nl = 1; break;
    case T_SMALL: case T_SUB: case T_SUP: f->style |= F_SMALL; break;
    case T_U: case T_INS: f->style |= F_UNDER; break;
    case T_S: case T_STRIKE: case T_DEL: f->style |= F_STRIKE; break;
    case T_H1: f->style = (uint8_t)((f->style & ~(F_SMALL | F_H2)) | F_H1); break;
    case T_H2: f->style = (uint8_t)((f->style & ~(F_SMALL | F_H1)) | F_H2); break;
    case T_H3: case T_H4: case T_H5: case T_H6: f->style = (uint8_t)((f->style & ~(F_SMALL | F_H1 | F_H2)) | F_BOLD); break;
    case T_CENTER: f->align = 1; break;
    case T_CAPTION: f->align = 1; f->style |= F_BOLD; break;
    case T_BLOCKQUOTE: f->left = (int16_t)(f->left + 24); f->right = (int16_t)(f->right + 16); f->color = WC_GREY; break;
    case T_DD: f->left = (int16_t)(f->left + 24); break;
    case T_UL: case T_MENU: f->left = (int16_t)(f->left + 22); f->list = 1; f->list_n = 0; break;
    case T_OL: f->left = (int16_t)(f->left + 26); f->list = 2; f->list_n = (uint16_t)(attr_int("start", 1) - 1); break;
    case T_LI: {
        frame_t *l = sp >= 2u ? &st[sp - 2u] : 0; witem_t *it;
        unsigned d = list_depth();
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
        } else {
            it = line_add(WI_BULLET); it->flags = MARKER; it->color = f->color == WC_WHITE ? WC_BLACK : f->color;
            it->x = (int16_t)(left_edge() - 12); it->w = 5; it->h = 5;
            if (d >= 2u) { it->kind = WI_FRAME; }
        }
        break; }
    case T_A:
        if ((v = attr("href")) != 0 && *v && !web_strnieq(v, "javascript:", 11)) f->link = add_link(v);
        else if (!f->link) f->link = 0;
        break;
    case T_TD: case T_TH: {
        frame_t *row = sp >= 2u ? &st[sp - 2u] : 0;
        if (t == T_TH) f->style |= F_BOLD;
        if (row && (row->tag == T_TR)) { if (row->cells++ && nline) pend_gap = 16; }
        break; }
    case T_FONT:
        if ((v = attr("color")) != 0) {
            if (web_strieq(v, "red") || web_strnieq(v, "#f00", 4) || web_strnieq(v, "#ff0000", 7) || web_strnieq(v, "#c00", 4)) f->color = WC_RED;
            else if (web_strieq(v, "green") || web_strnieq(v, "#008000", 7) || web_strnieq(v, "#0f0", 4)) f->color = WC_GREEN;
            else if (web_strieq(v, "blue") || web_strnieq(v, "#00f", 4) || web_strnieq(v, "#0000ff", 7)) f->color = WC_NAVY;
            else if (web_strieq(v, "gray") || web_strieq(v, "grey") || web_strnieq(v, "#808080", 7) || web_strnieq(v, "#666", 4)) f->color = WC_GREY;
            else if (web_strieq(v, "white") || web_strnieq(v, "#fff", 4)) f->color = WC_BLACK;   /* white on our white page */
        }
        break;
    case T_Q: text_cp(0x201e); break;
    case T_FORM: case T_FIELDSET: break;
    default: break;
    }
}
static void close_tag(unsigned t)
{
    static const unsigned none[] = {0};
    static const unsigned stop_block[] = {T_TABLE, T_TD, T_TH, 0};
    int idx;
    if (t == T_BR) { open_tag(T_BR); return; }
    if (t == T_P && in_scope(T_P, stop_block) < 0) { block_break(8); return; }   /* </p> without <p> */
    idx = in_scope(t, (t == T_TD || t == T_TH || t == T_TR) ? stop_block + 1 : none);
    if (t == T_TR) idx = in_scope(t, stop_block + 0);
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
    if (tag_prop(t) & P_RAW) {
        uint32_t e = skip_raw(s, len, i, name);
        if (t == T_TEXTAREA) open_tag(t), close_tag(t);
        while (e < len && s[e] != '>') ++e;
        return e < len ? e + 1u : len;
    }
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

void web_layout(wpage_t *p, const uint8_t *s, uint32_t len, int16_t width, const char *charset, int plain)
{
    uint32_t i = 0;
    pg = p; page_w = width;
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
    st[0].color = WC_BLACK; sp = 1;
    nline = 0; nword = 0; cy = 6; pend_v = 0; pend_space = 0; pend_gap = 0; first_block = 1;
    lx = line_left = left_edge();
    if (plain) { st[0].pre = 1; st[0].style = F_MONO; }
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
    uint32_t lo = 0, hi = p->nitems, i;
    while (lo < hi) { uint32_t mid = (lo + hi) / 2u; if (p->items[mid].y + 64 < y) lo = mid + 1u; else hi = mid; }
    for (i = lo; i < p->nitems; ++i) {
        const witem_t *it = &p->items[i];
        if (it->y > y + 64) break;
        if (x >= it->x && x < it->x + (int)it->w && y >= it->y && y < it->y + (int32_t)it->h) return (int32_t)i;
    }
    return -1;
}
