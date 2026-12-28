#ifndef ATOS_STATS_H
#define ATOS_STATS_H
/* One place to read what the system is doing - for tests, tools and people.
 *
 * atos_stats  : performance counters, refreshed once per WM frame (50 Hz).
 * atos_ui     : what is on screen - windows (z-order) and the named items the
 *               desktop publishes (icons, file rows, menu titles), so a test
 *               can say "double-click HWTEST in window TOS" instead of x,y.
 *
 * Both live at fixed kernel symbols and are read from the host with ONE
 * memory dump each (tools/atosctl.py).  Layout rules: only uint32_t / int16_t
 * / uint16_t / uint8_t / char arrays, natural 68000 alignment, no pointers.
 * Bump the VERSION when a field is added; tools check magic, version, size.
 *
 * Time unit: "hires" counts = Timer C (50 Hz) x 246 = 12300 per second,
 * 81.30 us each.  hires_hz says so explicitly, so nobody has to guess.
 */
#include <stdint.h>

#define ATOS_STATS_MAGIC   0x41535441u   /* 'ASTA' */
#define ATOS_STATS_VERSION 1u
#define ATOS_STATS_KINDS   16u

typedef struct {
    uint32_t magic,version,size;
    uint32_t hires_hz;            /* counts per second of every *_t field (12300) */
    uint32_t ticks;               /* Timer C ticks since boot (50 Hz) */
    uint32_t frames;              /* WM frame ticks */
    /* compositor (cumulative, hires counts) */
    uint32_t composes;
    uint32_t compose_t;           /* whole compose pass */
    uint32_t recompose_t;         /* pixel copies (windows into the frame) */
    uint32_t deco_t;              /* window chrome */
    uint32_t cursor_t;            /* pointer */
    uint32_t compose_last_t;      /* the most recent compose pass */
    uint32_t compose_max_t;       /* the slowest compose since boot */
    uint32_t damage_px;           /* damaged pixels submitted */
    uint32_t blit_px;             /* pixels copied by the compositor */
    /* video output (frame buffer -> card) */
    uint32_t flush_calls;
    uint32_t flush_t;
    uint32_t flush_words;         /* 16-bit words written to the card */
    uint32_t flush_max_t;
    /* application drawing (display lists) */
    uint32_t batches;
    uint32_t batch_t;
    uint32_t batch_max_t;
    uint32_t text_t;              /* time inside text drawing */
    uint32_t glyphs;              /* glyphs drawn */
    uint32_t kind_t[ATOS_STATS_KINDS];   /* per gui_draw kind (GUI_FILL ...) */
    uint32_t kind_n[ATOS_STATS_KINDS];
    /* window manager events */
    uint32_t raises;              /* a window was brought to the front */
    uint32_t shows;               /* a new desktop window appeared (complete) */
    uint32_t show_wait_last;      /* Timer C ticks it waited for its first paint */
    uint32_t windows;             /* windows registered now */
    /* memory */
    uint32_t mem_free_tt,mem_free_st;     /* bytes; 0 = unknown */
} atos_stats_t;

#define ATOS_UI_MAGIC   0x41545549u      /* 'ATUI' */
#define ATOS_UI_VERSION 1u
#define ATOS_UI_WINDOWS 8u
#define ATOS_UI_ITEMS   64u

/* flags: bit0 visible, bit1 no chrome (full-screen surface), bit2 desktop
   canvas, bit3 minimised; focused = 1 for the window with the keyboard. */
typedef struct {
    int16_t x,y;uint16_t w,h;     /* frame on screen (title bar included) */
    uint16_t handle;              /* client handle (desktop: 2,8,9 files, 3 trash ...) */
    uint8_t flags,focused;
    uint32_t owner;               /* owning process id */
    char title[24];
} atos_ui_window_t;               /* 40 bytes */

/* An item the desktop published.  handle 0 = screen coordinates (desktop
   icons, menu titles); otherwise relative to that window's CLIENT origin
   (frame.x, frame.y + 16), so moving a window does not stale its rows. */
enum {ATOS_UI_ICON=1,ATOS_UI_ROW,ATOS_UI_MENU,ATOS_UI_BUTTON};
typedef struct {
    int16_t x,y;uint16_t w,h;
    uint16_t handle,kind;
    char label[16];
} atos_ui_item_t;                 /* 28 bytes */

typedef struct {
    uint32_t magic,version,size;
    uint32_t seq;                 /* changes whenever anything below changes */
    uint32_t window_count;        /* bottom .. top */
    atos_ui_window_t win[ATOS_UI_WINDOWS];
    uint32_t item_owner;          /* pid that published the items */
    uint32_t item_count;
    atos_ui_item_t item[ATOS_UI_ITEMS];
} atos_ui_t;

#endif
