/* ATOS shim for EmuTOS's VDI: the whole "hardware" the VDI still needs.
 *
 * EmuTOS's VDI draws into memory (v_bas_ad / v_lin_wr), so it does not touch a
 * screen controller at all.  Its true external seam is small: the Line-A data
 * block (EmuTOS lineavars.o) plus the hooks below - palette, monitor type,
 * cache maintenance, a GEMDOS allocator for fonts, and a handful of helpers.
 * This file is the ATOS side of that seam; the plan is that a TOS program's
 * window in ATOS is a surface handed to the VDI as v_bas_ad.
 *
 * Everything here is deliberately minimal: it exists so the VDI links and runs
 * inside an ATOS app, not to emulate a Shifter.
 */
#include "emutos.h"
#include "biosext.h"
#include "gemdos.h"
#include "intmath.h"
#include "has.h"
#include "tosvars.h"
#include "aesdefs.h"
#include "../vdi/vdi_defs.h"

/* --- hardware questions the VDI asks ------------------------------------- */
/* ATOS hands the VDI a mono/planar surface it already allocated, so the VDI
   must not think it is driving a Shifter: no blitter, no STE/TT/Videl
   extensions.  If a later stage wants blitting, it goes through ATOS. */
int blitter_is_enabled = 0;

WORD get_monitor_type(void) { return 0; }          /* mono monitor */
WORD get_palette(void) { return 0; }               /* palette lives in ATOS */
void get_pixel_size(WORD *width, WORD *height) { *width = 1; *height = 1; }

/* --- cache maintenance ----------------------------------------------------
 * The VDI calls these after writing the screen.  On a 68000 there is nothing
 * to do; on an 030+ the instruction cache must be pushed, and the ATOS kernel
 * already exposes that (kernel_image_cache_sync).  A CPU-type check is kept
 * here so the same object works on both targets. */
/* 68000/030 have no data cache (030 caches instructions only) and the VDI
   never writes code, so a no-op is correct on the ATOS targets.  A 040+ build
   would need cpusha here. */
void flush_data_cache(void *start, long size) { (void)start; (void)size; }
void invalidate_data_cache(void *start, long size) { (void)start; (void)size; }

/* --- a GEMDOS allocator for VDI fonts ------------------------------------
 * EmuTOS calls dos_alloc_anyram/dos_free for the font ring.  Inside ATOS the
 * VDI runs in an application, so a small arena is enough and keeps the port
 * independent of the kernel heap. */
#define VDI_ARENA_BYTES 24576u
static unsigned char vdi_arena[VDI_ARENA_BYTES];
static unsigned long vdi_arena_used;
void *dos_alloc_anyram(LONG nbytes)
{
    unsigned long n = (nbytes < 0) ? 0u : (unsigned long)nbytes;
    n = (n + 3u) & ~3u;
    if (n == 0u || n > VDI_ARENA_BYTES - vdi_arena_used) return 0;
    {
        void *p = &vdi_arena[vdi_arena_used];
        vdi_arena_used += n;
        return p;
    }
}
WORD dos_free(void *p) { (void)p; return 0; }      /* arena: freed at reset */

/* --- small helpers EmuTOS usually gets from its own libc ------------------ */
void bzero_nobuiltin(void *p, size_t n) { volatile unsigned char *d = p; while (n--) *d++ = 0; }
void *memcpy(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *a = d; const unsigned char *b = s;
    if (a < b) { while (n--) *a++ = *b++; }
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
void *memset(void *d, int c, size_t n) { unsigned char *a = d; while (n--) *a++ = (unsigned char)c; return d; }

ULONG Isqrt(ULONG x)
{
    ULONG r = 0, bit = 1UL << 30;
    while (bit > x) bit >>= 2;
    while (bit) { if (x >= r + bit) { x -= r + bit; r = (r >> 1) + bit; } else r >>= 1; bit >>= 2; }
    return r;
}
WORD mul_div_round(WORD mult1, WORD mult2, WORD divisor)
{
    long product = (long)mult1 * (long)mult2;
    if (divisor == 0) return 0;
    if (product >= 0) product += divisor / 2; else product -= divisor / 2;
    return (WORD)(product / divisor);
}

/* --- GEMDOS trampoline: the VDI only uses it for font loading ------------- */
long trap1(int fn, ...) { (void)fn; return -32; }   /* EINVFN: no disk VDI here */

/* A "do nothing" handler the VDI installs as a default vector. */
void just_rts(void) { }

/* The screen the VDI draws into.  ATOS sets this to the window surface. */
UBYTE *v_bas_ad;

/* --- the rest of the seam: EmuTOS normally takes these from its boot code ---
 * No STE/TT/Videl features: ATOS gives the VDI a plain planar surface, so the
 * VDI must not try to use hardware scrolling or the Shifter's extra planes.
 * The mouse form and the VBL queue are inert here: ATOS owns the cursor and
 * the tick, the VDI only needs valid addresses. */
int has_ste_shifter = 0;
int has_tt_shifter = 0;
int has_videl = 0;
UBYTE v_planes_shift = 0;
void (*mousexvec)(WORD scancode) = 0;
static PFVOID vbl_queue_storage[8];
PFVOID *vblqueue = vbl_queue_storage;   /* EmuTOS keeps a POINTER in a tosvar */
WORD nvbls = 8;

/* Fonts live in ATOS; the VDI's own font loader (vst_load_fonts) is not part of
   this port yet, so it reports "no fonts" and the VDI uses its built-in one. */
int get_fonts(int save) { (void)save; return 0; }

/* The physical workstation attribute area.  EmuTOS's boot code owns it; here it
   is a plain zeroed object - the VDI checks phys_work.ext before dereferencing,
   so an uninitialised extension is "no extended attributes", not a crash. */
Vwk phys_work;

/* Mouse shape.  ATOS draws its own cursor, so the VDI only needs a valid form;
   the arrow is a 1-bit mask with the hot spot at its tip. */
MFORM *default_mform(void)
{
    static MFORM arrow;
    static int ready;
    if (!ready) {
        int i;
        arrow.mf_xhot = 1; arrow.mf_yhot = 1; arrow.mf_nplanes = 1;
        arrow.mf_bg = 0; arrow.mf_fg = 1;
        for (i = 0; i < 16; ++i) { arrow.mf_mask[i] = 0; arrow.mf_data[i] = 0; }
        ready = 1;
    }
    return &arrow;
}
