/* web_css.h - the CSS subset of WebATOS (31.12.2026, stage B).
 *
 * Selectors: tag, *, .class, #id, compounds of them, descendant (space) and
 * child (>) combinators, :link / :visited, :root.  Anything else (attribute
 * selectors, :hover, ::before, siblings...) drops that selector.
 * @media: screen / all / (min-width) / (max-width) against the page width;
 * print and dark-scheme blocks are skipped.  @supports is entered, other
 * at-rules skipped.  !important wins over normal declarations.
 * Properties: display, visibility, color, background(-color), font-weight,
 * font-style, font-size, font-family (monospace), text-align,
 * text-decoration, white-space, list-style(-type), margin/padding-left,
 * position + clip/size (the "screen reader only" pattern = hidden), width
 * (tables), border (tables).
 */
#ifndef WEB_CSS_H
#define WEB_CSS_H
#include <stdint.h>

/* what one rule (or style="") sets; S_* bits say which fields are set */
#define S_DISPLAY  0x0001u
#define S_COLOR    0x0002u
#define S_BG       0x0004u
#define S_WEIGHT   0x0008u
#define S_ITALIC   0x0010u
#define S_SIZE     0x0020u
#define S_MONO     0x0040u
#define S_ALIGN    0x0080u
#define S_DECO     0x0100u
#define S_PRE      0x0200u
#define S_LIST     0x0400u
#define S_INDENT   0x0800u
#define S_HIDDEN   0x1000u   /* visibility:hidden or the sr-only pattern */
#define S_WIDTH    0x2000u
#define S_BORDER   0x4000u
#define D_INLINE 0u
#define D_BLOCK 1u
#define D_NONE 2u
#define D_LISTITEM 3u
#define D_TABLE 4u
#define D_ROW 5u
#define D_CELL 6u
typedef struct {
    uint16_t set;
    uint8_t display, bold, italic, mono, align, deco;  /* deco: 0 none 1 underline 2 line-through */
    uint8_t pre, list_none, hidden, border;
    uint16_t size;            /* font size in CSS px *16, or 0x8000|percent (relative) */
    int16_t indent;           /* px */
    int16_t width;            /* px, or -percent */
    uint32_t color, bg;       /* 0xRRGGBB, bg 0xff000000 = transparent */
} css_delta_t;

typedef struct {              /* one open element, for matching */
    uint8_t tag, link, ncls, root;
    uint32_t id;
    uint32_t cls[4];
} css_elem_t;

void css_reset(void *mem, uint32_t bytes, int16_t page_w);
/* tag names -> ids: the layout's own table */
void css_set_tag_lookup(unsigned (*fn)(const char *name));
void css_parse(const char *s, uint32_t len);
/* all matching rules for stack[depth-1] merged in cascade order into *out */
int css_match(const css_elem_t *stack, unsigned depth, css_delta_t *out);
void css_inline(const char *decls, css_delta_t *out);
uint32_t css_hash(const char *s, uint32_t n);
uint32_t css_rules(void);
#endif
