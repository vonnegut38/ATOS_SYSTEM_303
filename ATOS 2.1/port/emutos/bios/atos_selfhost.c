/*
 * atos_selfhost.c - host table compiled into the image, for tests only
 *
 * The real world gets its table from ATOS at ATOS_HOST_ADDR (0x03F00000).  To
 * test the MACHINE_ATOS build on its own - no ATOS, no loader, no thread - this
 * file provides a table with:
 *
 *   screen  -> a 32 000 byte buffer in ST-RAM, and the selftest points the
 *              Shifter at it, so a Hatari screenshot shows exactly what the
 *              world drew (not the ATOS console, not an unset VOFA card)
 *   clock   -> MFP Timer C, programmed the way EmuTOS/ATOS do it
 *   disk    -> the synthetic AHDI+FAT12 volume from bios/atos_selfdisk.c
 *
 * Build:
 *   make 256 ELF=1 DEF='-DTARGET_PRG -DMACHINE_ATOS -DATOS_SELFTEST \
 *                      -DATOS_HOST_OBJ=atos_selfhost_table'
 *
 * It is NOT part of the product build.
 *
 * Copyright (C) 2026 The ATOS project.  GPL-2.0-or-later, like EmuTOS.
 */

#include "emutos.h"
#include "atos.h"

#ifdef ATOS_SELFTEST

/* The screen lives in ST-RAM the Shifter actually reads.  0x3F8000 is 256-byte
   aligned, above the world image and below phystop (4 MB). */
#define SELFTEST_SCREEN_ADDR 0x003f8000UL
#define SELFTEST_SCREEN_SIZE (640u * 400u / 8u)

#define MFP_VR      0xfffffa17UL
#define MFP_IERB    0xfffffa09UL
#define MFP_IMRB    0xfffffa15UL
#define MFP_ISRB    0xfffffa11UL
#define MFP_TCDCR   0xfffffa1dUL
#define MFP_TCDR    0xfffffa23UL

static void selfhost_flush(void)
{
}

static void selfhost_set_color(ULONG index, ULONG rgb)
{
    (void)index;
    (void)rgb;			/* the test surface is mono */
}

static LONG selfhost_ikbd_read(UBYTE *buffer, ULONG max)
{
    (void)buffer;
    (void)max;
    return 0;			/* no input in the standalone test */
}

/* Point the Shifter at the world's buffer and force 640x400 mono (71 Hz). */
static void selfhost_set_shifter(void)
{
    ULONG a = SELFTEST_SCREEN_ADDR;

    *(volatile UBYTE *)(ULONG)0xffff8260 = 0x02;	/* mono */
    *(volatile UBYTE *)(ULONG)0xffff8201 = (UBYTE)(a >> 16);
    *(volatile UBYTE *)(ULONG)0xffff8203 = (UBYTE)(a >> 8);
    *(volatile UBYTE *)(ULONG)0xffff820d = (UBYTE)a;	/* low byte, ST only */
}

/*
 * Test-only tick source: MFP Timer C at 200 Hz.
 *
 * Two bits are needed and both were missing in the first attempt: IERB (event
 * enable) AND IMRB (interrupt mask).  Without IERB the event never even sets
 * IPRB, which is exactly what an IPRB/ISRB read of 0 meant.  The prescaler is
 * /200 and the counter 246 (12288/246 = 50 Hz) - the values ATOS uses, so the
 * Timer D nibble of TCDCR stays untouched (it is a shared register and the
 * ATOS ROM keeps its time on Timer D).
 */
void atos_selfhost_start_tick(void)
{
    *(volatile ULONG *)(ULONG)0x114 = (ULONG)(ULONG)atos_selftick_isr; /* MFP vector 0x45 */
    *(volatile UBYTE *)MFP_VR = 0x40;				/* vector base */
    *(volatile UBYTE *)MFP_TCDCR = (UBYTE)((*(volatile UBYTE *)MFP_TCDCR & 0x0f) | 0x70);
    *(volatile UBYTE *)MFP_TCDR = 246;				/* 12288/246 ~ 50 Hz */
    *(volatile UBYTE *)MFP_IERB |= 0x20;			/* event enable: Timer C */
    *(volatile UBYTE *)MFP_IMRB |= 0x20;			/* interrupt mask: Timer C */
    __asm__ __volatile__("move.w #0x2300,%%sr" ::: "memory");	/* let level 6 in */
}

/* The table MUST be writable: the world stores diagnostics in it (boot stage,
   counters) and atos_selfhost_init() patches in the disk entry points.  In a
   ROM build a `const` table would live in ROM and every one of those writes
   would vanish - which is exactly what the first ROM run showed: a table full
   of zeros.  In EmuTOS a ROM image keeps its variables in RAM (the stram
   region), so a plain .bss object is right. */
atos_host_t atos_selfhost_table;

/* Filled at runtime: the disk functions live in atos_selfdisk.c and the table
   above is a static initializer, so patch them in here. */
void atos_selfhost_init(void)
{
    atos_host_t *t = &atos_selfhost_table;

    t->version = ATOS_HOST_VERSION;
    t->hz_rez = 640ul;
    t->vt_rez = 400ul;
    t->planes = 1ul;
    t->screen = (UBYTE *)SELFTEST_SCREEN_ADDR;
    t->st_base = 0ul;
    t->st_size = 4ul * 1024ul * 1024ul;		/* whole 4 MB ST-RAM */
    t->tt_base = 0ul;
    t->tt_size = 0ul;				/* no alt-RAM in the test */
    t->flush = selfhost_flush;
    t->set_color = selfhost_set_color;
    t->ikbd_read = selfhost_ikbd_read;
    t->read_sectors = atos_selfdisk_read_sectors;
    t->write_sectors = atos_selfdisk_write_sectors;
    t->disk_sectors = 1442ul;			/* 2 + 720 KB volume */
    t->pending_ticks = 0ul;
    t->boot_stage = 0ul;
    t->ticks_taken = 0ul;
    t->vdi_calls = 0ul;
    t->vdi_opcode = 0ul;
    t->aes_calls = 0ul;

    selfhost_set_shifter();
}

#endif /* ATOS_SELFTEST */
