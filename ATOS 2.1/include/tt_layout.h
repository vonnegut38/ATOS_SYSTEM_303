/*
 * tt_layout.h - where the TOS world, the exclusive ST mode and the TOS
 * personality live in TT-RAM.  Two profiles, chosen at boot from the size
 * of TT-RAM (kmem_init):
 *
 *   64: 64 MB (TF536)          pool 0x01000000-0x02FFFFFF, world window
 *       0x03000000-0x03FFFFFF, TOS TPA 0x04000000-0x04FFFFFF
 *   16: 16..63 MB (PAK68/3 + FRAK/1 16 MB)  pool 0x01000000-0x017FFFFF,
 *       world window 0x01800000-0x01BFFFFF, TOS TPA 0x01C00000-0x01FFFFFF
 *    0: less than 16 MB - no world, no exclusive ST mode
 *
 * The EmuTOS images are linked for one profile each (port/emutos
 * include/config.h, ATOS_TT16): WORLD.IMG/STTOS.IMG and WORLD16.IMG/
 * STTOS16.IMG.  Keep the host/params/window addresses in step with it.
 */
#ifndef ATOS_TT_LAYOUT_H
#define ATOS_TT_LAYOUT_H
#include <stdint.h>

typedef struct tt_layout {
    uint32_t profile;                  /* 0, 16 or 64 */
    uint32_t pool_end;                 /* the kernel heap stops here */
    uint32_t win_base, win_text;       /* world window, its image text */
    uint32_t altram_lo, altram_hi;     /* the world's alt-RAM pool */
    uint32_t screen;                   /* the world's TT screen (32000 B) */
    uint32_t host;                     /* host table (+0x600 mailbox, +0x780 kill stub) */
    uint32_t params;                   /* exclusive ST mode parameters (host + 0x8000) */
    uint32_t tpa_lo, tpa_hi;           /* TOS personality TPA */
    const char *world_img, *sttos_img;
} tt_layout_t;

extern tt_layout_t g_tt;
void tt_layout_init(uint32_t tt_total);

#endif
