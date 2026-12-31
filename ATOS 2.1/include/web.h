/* web.h - WEB.APP, the ATOS web browser (31.12.2026).
 *
 * Pieces
 *   web_html.c    HTML tokenizer (tolerant, HTML5 style) and the layout:
 *                 source bytes -> display list (text runs, boxes, links)
 *   web_render.c  fonts (include/web_fonts.inc) and drawing of a display
 *                 list into an 8 bpp buffer
 *   web_http.c    URLs, HTTP/1.1 requests and responses (chunked, redirects)
 *   web_app.c     window, tabs, address bar, network state machine
 * web_html.c and web_render.c have no ATOS calls: tests/web_host.c runs them
 * on the PC and writes the page as a PNG.
 */
#ifndef WEB_H
#define WEB_H
#include <stdint.h>

/* colours: palette indices (8 bpp).  0/1 are the system black/white;
   236..255 are set by WEB.APP at start (web_palette[]). */
#define WC_BLACK 0u
#define WC_WHITE 1u
#define WC_BASE 236u
enum { WC_LINK = WC_BASE, WC_VISITED, WC_BAR, WC_BAR2, WC_DARK, WC_TAB, WC_GREY, WC_RED, WC_GREEN,
       WC_NAVY, WC_SEL, WC_LIGHTBLUE, WC_YELLOW, WC_ORANGE, WC_TEAL, WC_MAROON, WC_OLIVE,
       WC_PREBG, WC_BORDER, WC_PURPLE };
extern const uint16_t web_palette[20];     /* 0xRGB for WC_BASE.. */
/* draw logical colour 'logical' with palette entry 'real' */
void web_map_set(uint8_t logical, uint8_t real);
uint8_t web_map_get(uint8_t logical);

/* fonts */
enum { WF_NORMAL, WF_BOLD, WF_ITALIC, WF_H1, WF_H2, WF_MONO, WF_SMALL, WF_COUNT };

#define WEB_CSS_LINKS 6u
#define WEB_IMG_MAX 64u
typedef struct {             /* an <img> of the page */
    uint32_t src;            /* offset into str (as written in the page) */
    uint32_t hash;
    int16_t w, h;            /* width= / height=, -1 unknown */
} wimgreq_t;
typedef struct {             /* an image the browser has for the page */
    uint32_t hash;
    uint16_t w, h;           /* the size it was decoded to (= shown) */
    uint8_t state;           /* WIS_* */
    uint8_t *pix;            /* w*h palette indices when WIS_OK */
} wimgref_t;
enum { WIS_IDLE, WIS_QUEUED, WIS_LOADING, WIS_OK, WIS_FAIL };

/* display list */
#define WI_TEXT 0u
#define WI_RECT 1u           /* filled rectangle */
#define WI_FRAME 2u          /* 1 px outline */
#define WI_BULLET 3u
#define WI_IMAGE 4u          /* placeholder (stage A: frame + alt text item) */
#define WF_UNDERLINE 1u
#define WF_STRIKE 2u
typedef struct {
    uint8_t kind, font, color, flags;
    int16_t x; uint16_t w;
    int32_t y; uint16_t h;
    uint16_t link;           /* 1.. = links[link-1], 0 none */
    uint32_t text;           /* WI_TEXT: offset into glyphs[] */
    uint16_t len;
    uint16_t pad;
} witem_t;

typedef struct {
    uint32_t href;           /* offset into strpool */
} wlink_t;

/* a laid-out page: everything lives in one memory block (web_page_init) */
typedef struct {
    witem_t *items; uint32_t nitems, maxitems;
    uint16_t *glyphs; uint32_t nglyphs, maxglyphs;
    wlink_t *links; uint32_t nlinks, maxlinks;
    char *str; uint32_t nstr, maxstr;
    int32_t height;          /* document height in pixels */
    int16_t width;
    char title[96];          /* UTF-8 */
    char base[256];          /* <base href> */
    uint8_t truncated;       /* ran out of room: the end is missing */
    uint8_t images;          /* count of <img> */
    uint8_t bg;              /* page background (palette index) */
    uint8_t ncss;            /* <link rel=stylesheet>: hrefs in str */
    uint32_t css[WEB_CSS_LINKS];
    /* images: what the page asks for (filled by web_layout) ... */
    uint16_t nimgs;
    wimgreq_t imgs[WEB_IMG_MAX];
    /* ... and what the browser has (set by the app; web_layout adds the
       images it has not seen yet as WIS_IDLE, up to maximgtab) */
    wimgref_t *imgtab; uint16_t nimgtab, maximgtab;
    uint8_t img_on;          /* 1: images are loaded (boxes); 0: alt text, click loads */
} wpage_t;
uint32_t web_img_hash(const char *src);

/* memory: maxitems etc. from the block size */
int web_page_init(wpage_t *p, void *mem, uint32_t bytes);
/* charset: "utf-8", "iso-8859-2"... from Content-Type, or 0 */
/* css: the page's external stylesheets (already fetched), 0 if none */
void web_layout(wpage_t *p, const uint8_t *src, uint32_t len, int16_t width, const char *charset, int plain,
                const char *css, uint32_t css_len);
/* memory for the CSS rules (once, at start) */
void web_css_memory(void *mem, uint32_t bytes);
const char *web_link(const wpage_t *p, uint16_t link);
int32_t web_item_at(const wpage_t *p, int x, int32_t y);   /* index or -1 */

/* fonts / rendering */
int web_font_h(unsigned f);
int web_font_asc(unsigned f);
int web_glyph_adv(unsigned f, uint16_t g);
uint16_t web_glyph_of(uint32_t cp);        /* glyph index ('?' if none) */
int web_text_w(unsigned f, const uint16_t *g, unsigned n);
typedef struct { uint8_t *pix; int w, h, pitch; int cx0, cy0, cx1, cy1; } wsurf_t;
void web_fill(wsurf_t *s, int x, int y, int w, int h, uint8_t c);
void web_frame(wsurf_t *s, int x, int y, int w, int h, uint8_t c);
int web_draw_glyphs(wsurf_t *s, int x, int y, unsigned f, uint8_t c, const uint16_t *g, unsigned n);
int web_draw_utf8(wsurf_t *s, int x, int y, unsigned f, uint8_t c, const char *t, int maxw);
int web_utf8_w(unsigned f, const char *t);
/* page area (sx, sy) .. on the surface; scroll = document y at sy */
void web_draw_page(wsurf_t *s, const wpage_t *p, int sx, int sy, int w, int h, int32_t scroll, int hover_link);

/* small helpers */
uint32_t web_strlen(const char *s);
void web_strcpy(char *d, const char *s, uint32_t cap);
int web_strieq(const char *a, const char *b);
int web_strnieq(const char *a, const char *b, uint32_t n);
void web_memcpy(void *d, const void *s, uint32_t n);
void web_memset(void *d, int v, uint32_t n);
uint32_t web_utf8_next(const char **s);    /* decode one code point */
#endif
