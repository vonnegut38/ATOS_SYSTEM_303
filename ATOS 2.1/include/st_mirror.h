/*
 * st_mirror.h - ATOS exclusive ST mode: the resident Shifter -> ET4000 mirror.
 *
 * In the exclusive ST mode ATOS hands the whole machine to a plain EmuTOS
 * (RAM-TOS, \SYSTEM\STTOS.IMG) so games and demos can own every chip, as on a
 * real ST.  Nobody watches the Shifter's own output (no colour monitor), so a
 * small position-independent blob in TT-RAM - which an ST program never
 * touches - shows the Shifter screen on the VOFA/ET4000 card:
 *
 *   - the VBR points at a 256-entry table built by ATOS.  Every entry is a
 *     trampoline "move.l (n*4).w,-(sp); rts", so the vectors the OS and the
 *     game write into page 0 keep working exactly as with VBR = 0;
 *   - the VBL entry (vector 28) first runs mirror_frame(): it reads the
 *     Shifter base, resolution and palette and copies the 16-pixel groups that
 *     changed since the last frame to the card (640x480, 16 colours, planar
 *     layout of kgfx_planar4.h), doubling ST low resolution to 640x400;
 *   - the bus error entry (vector 2) completes READS from the empty ROM area
 *     0xFC0000-0xFEFFFF with zeros (a TOS 1.x ROM lives there on an ST; some
 *     games checksum it) and forwards everything else to the page-0 handler.
 *
 * Layout of the blob (st_mirror_entry.S):
 *   +0  bra launch        (src, dst, bytes, entry, vbr) - never returns
 *   +4  bra vbl_entry
 *   +8  bra buserr_entry
 *   +12 bra acia_entry    (keyboard: Alt+F4 asks "end the game?")
 *   +16 struct st_mirror_state *  (filled by ATOS)
 *   +20 'MIRR'
 *
 * Shared by the blob (-m68020 -mpcrel) and the kernel: fixed-size fields only.
 */
#ifndef ATOS_ST_MIRROR_H
#define ATOS_ST_MIRROR_H
#include <stdint.h>

#define ST_MIRROR_MAGIC     0x4d495252u    /* 'MIRR' */
#define ST_MIRROR_OFF_LAUNCH 0u
#define ST_MIRROR_OFF_VBL    4u
#define ST_MIRROR_OFF_BUSERR 8u
#define ST_MIRROR_OFF_ACIA   12u          /* IKBD ACIA interrupt (MFP vector 0x118) */
#define ST_MIRROR_OFF_STATE  16u
#define ST_MIRROR_OFF_MAGIC  20u

/* Exclusive-mode parameters for the RAM-TOS (port/emutos, -DATOS_EXCL). */
#define ST_EXCL_PARAMS      0x03F08000u
#define ST_EXCL_MAGIC       0x4558434cu    /* 'EXCL' */

#define ST_MIRROR_W         640u
#define ST_MIRROR_H         480u
#define ST_MIRROR_PITCH     320u           /* 4 bytes per 8 pixels */
#define ST_MIRROR_TOP       40u            /* 400 visible lines, centred */

typedef struct st_mirror_state {
    uint32_t magic;
    volatile uint8_t *card;                /* VOFA_MEM */
    volatile uint8_t *io;                  /* VOFA_IO (VGA ports at +0x3c0) */
    uint32_t frames;                       /* VBLs seen */
    uint32_t mirrored;                     /* frames actually compared */
    uint32_t groups;                       /* 16-pixel groups written */
    uint32_t base;                         /* screen base of the last frame */
    uint16_t pal[16];                      /* palette on the card */
    uint8_t  res;                          /* resolution on the card, 0xff = none */
    uint8_t  valid;                        /* shadow matches the card */
    uint8_t  every;                        /* mirror every n-th VBL (1 = all) */
    uint8_t  phase;
    uint8_t  dac[64];                      /* 6-bit gun -> value for this RAMDAC */
    uint16_t dbl[256];                     /* byte -> 16 bits, every bit doubled */
    /* bus error diagnostics */
    uint32_t be_count, be_done, be_addr, be_pc, be_ssw, be_fmt, be_op;
    /* Alt+F4: keyboard bytes seen after the program's ACIA handler */
    uint32_t kb_bytes, kb_dialogs;
    uint8_t  kb_alt, kb_skip, quit_req, kb_pad;
    uint8_t  shadow[32000];                /* ST screen as shown on the card */
} st_mirror_state_t;

#endif
