/*
 * atos_selfhost.c - host table compiled into the image, for tests only
 *
 * The real world gets its table from ATOS at ATOS_HOST_ADDR (0x03F00000).  To
 * test the MACHINE_ATOS build on its own - no ATOS, no loader, no thread - this
 * file provides a table with the live framebuffer as the screen, built with:
 *
 *   make 256 ELF=1 DEF='-DTARGET_PRG -DMACHINE_ATOS -DATOS_SELFTEST \
 *                      -DATOS_HOST_PTR=atos_selfhost_table'
 *
 * Then EmuTOS draws its own desktop through the machine layer that ATOS will
 * normally provide, and a screenshot proves the layer works.  It is NOT part
 * of the product build.
 *
 * Copyright (C) 2026 The ATOS project.  GPL-2.0-or-later, like EmuTOS.
 */

#include "emutos.h"
#include "atos.h"


#ifdef ATOS_SELFTEST

/* ATOS leaves the ET4000 (VOFA) framebuffer at 0xC00000; the BIOS programs
   the card to 800x600 mono (stride 100) on this profile, so the world must use
   the same geometry or every line drifts by 20 bytes. */
#define SELFTEST_SCREEN ((UBYTE *)0x00C00000UL)

static void selfhost_flush(void)
{
}

static void selfhost_set_color(UWORD index, UWORD rgb)
{
    (void)index;
    (void)rgb;			/* the card palette is ATOS's business */
}

static WORD selfhost_ikbd_read(UBYTE *buffer, WORD max)
{
    (void)buffer;
    (void)max;
    return 0;			/* no input in the standalone test */
}

/* Test-only: drive the world's tick from the real MFP Timer C, the way ATOS
   does it from its own Timer C handler.  Without it the world blocks in its
   first delay loop (it compares _hz_200 against a deadline). */
void atos_selfhost_start_tick(void)
{
    *(volatile ULONG *)(ULONG)0x114 = (ULONG)(ULONG)atos_selftick_isr; /* MFP timer C */
    /* The VBL comes from the video hardware (level 4 autovector, vector 28) and
       needs no MFP setup at all - the more reliable clock while there is no
       ATOS to drive the world. */
    *(volatile ULONG *)(ULONG)0x70 = (ULONG)(ULONG)atos_selftick_isr;
    *(volatile UBYTE *)(ULONG)0xfffffa17 = 0x40;     /* MFP vector base */
    *(volatile UBYTE *)(ULONG)0xfffffa15 |= 0x20;    /* IMRB: enable timer C */
    *(volatile UBYTE *)(ULONG)0xfffffa1d = 0x70;     /* TCDCR: timer C prescaler /200 */
    *(volatile UBYTE *)(ULONG)0xfffffa23 = 61;       /* TCDR: 12288/61 ~ 200 Hz */
    __asm__ __volatile__("move.w #0x2300,%%sr" ::: "memory");  /* let level 6 in */
}

atos_host_t atos_selfhost_table = {
    ATOS_HOST_VERSION,
    800,			/* hz_rez */
    600,			/* vt_rez */
    1,				/* planes: mono */
    SELFTEST_SCREEN,
    4UL * 1024U * 1024U,	/* ram_bytes: the ST-RAM of the test machine */
    selfhost_flush,
    selfhost_set_color,
    selfhost_ikbd_read,
    0,				/* tick: published by the world at init */
    atos_selfdisk_read_sectors,
    atos_selfdisk_write_sectors,
    1442UL			/* disk_sectors: 2 + 720 KB volume */
};

#endif /* ATOS_SELFTEST */
