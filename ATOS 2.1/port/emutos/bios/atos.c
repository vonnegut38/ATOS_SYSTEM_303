/*
 * atos.c - machine layer for the ATOS "TOS world" (MACHINE_ATOS)
 *
 * The world is EmuTOS built without Atari hardware: it runs as a thread inside
 * ATOS and gets its "hardware" from the host table at ATOS_HOST_ADDR
 * (include/atos.h).  This file is the whole bottom layer: screen geometry and
 * framebuffer, machine detection without probing, and the 50 Hz tick that
 * replaces the MFP/VBL interrupts.
 *
 * Copyright (C) 2026 The ATOS project.  GPL-2.0-or-later, like EmuTOS.
 */

#include "emutos.h"
#include "atos.h"
#include "tosvars.h"
#include "lineavars.h"
#include "biosdefs.h"
#include "ikbd.h"
#include "gemerror.h"
#include "disk.h"

/* _vbclock has no C declaration in EmuTOS (only the asm uses it): the TOS
   sysvar lives in bios/lineavars.S. */
extern volatile LONG vbclock;

/* Called by screen_get_current_mode_info() in bios/screen.c: this is what
   linea_init() turns into v_lin_wr and what the VDI takes its DEV_TAB from. */
void atos_get_current_mode_info(UWORD *planes, UWORD *hz_rez, UWORD *vt_rez)
{
    *planes = atos_host->planes;
    *hz_rez = atos_host->hz_rez;
    *vt_rez = atos_host->vt_rez;
}

/*
 * atos_screen_init_mode - screen_init_mode() for the world
 *
 * No monitor to detect and no Shifter to program: the host froze the world's
 * resolution when it created the window (640x400x1 for the mono world).
 */
void atos_screen_init_mode(void)
{
    /* Publish the tick entry so the host can drive the world's clock; before
       this the host must not call it (the table is still being filled in). */
    atos_host->tick = atos_tick;
    vblsem = 0;			/* VBL queue enabled; atos_tick() drives it */
#ifdef ATOS_SELFTEST
    /* Start the test tick HERE, not in machine_detect(): bios_init() calls
       mfp_init() after machine detection, and that disables the MFP
       interrupts we just enabled.  screen_init_mode() runs after it. */
    atos_selfhost_start_tick();
#endif
    V_REZ_HZ = atos_host->hz_rez;
    V_REZ_VT = atos_host->vt_rez;
    v_planes = atos_host->planes;
    sshiftmod = (atos_host->planes >= 4u) ? 0 : 2;	/* ST low / ST high */
}

/* atos_screen_init_address - the world's framebuffer is ATOS memory. */
void atos_screen_init_address(void)
{
    v_bas_ad = atos_host->screen;
    v_lin_wr = (UWORD)((atos_host->hz_rez / 8u) * atos_host->planes);
#ifdef ATOS_SELFTEST
    /*
     * Test-only marker: paint something only the world could have drawn, so a
     * screenshot proves the world owns the surface it was given.  Bypasses the
     * VDI on purpose - this runs before the VDI exists.
     */
    {
        UWORD w = atos_host->hz_rez, h = atos_host->vt_rez;
        UWORD wr = v_lin_wr;
        UBYTE *p = v_bas_ad;
        UWORD x, y;

        /* white horizontal bar across the middle third */
        for (y = h / 3u; y < (2u * h) / 3u; ++y)
            for (x = 0; x < w / 8u; ++x)
                p[y * wr + x] = 0xff;
        /* black border, two bytes thick */
        for (y = 0; y < h; ++y) {
            p[y * wr] = 0;
            p[y * wr + 1] = 0;
            p[y * wr + (w / 8u) - 1u] = 0;
            p[y * wr + (w / 8u) - 2u] = 0;
        }
        for (x = 0; x < w / 8u; ++x) {
            p[x] = 0; p[x + wr] = 0;
            p[(h - 1u) * wr + x] = 0; p[(h - 2u) * wr + x] = 0;
        }
    }
#endif
}

/*
 * atos_machine_detect - replace the hardware probing of machine_detect()
 *
 * There is no hardware to detect: the host tells us the memory size and the
 * screen.  EmuTOS's own detection would read Shifter/TT-RAM registers that
 * belong to ATOS, so it must not run at all.  The world's RAM is one block
 * handed over by ATOS; GEMDOS takes its pool from phystop and TT-RAM stays off.
 */
void atos_machine_detect(void)
{

    phystop = (UBYTE *)(ULONG)atos_host->ram_bytes;
    ramvalid = 0;
}

/*
 * atos_ikbd_poll - feed host input bytes into EmuTOS's own IKBD parser
 *
 * The host delivers raw IKBD bytes (what the ACIA would have delivered), so the
 * world keeps its keyboard state machine, kbdvec/mousevec and every program
 * that hooks them.  Only the transport is different: bytes are polled from the
 * host table instead of arriving as an ACIA interrupt.
 *
 * Packet rules used here are the IKBD ones: 0xF8..0xFB starts a three-byte
 * relative mouse report (header with buttons, dx, dy), everything else is a
 * single keyboard scancode (including the 0x80 release bit).
 */
static SBYTE atos_mouse[3];
static UBYTE atos_mouse_left;

static void atos_ikbd_poll(void)
{
    UBYTE b;

    if (atos_host->ikbd_read == NULL)
        return;

    while (atos_host->ikbd_read(&b, 1) == 1) {
        if (atos_mouse_left != 0) {
            atos_mouse[3 - atos_mouse_left] = (SBYTE)b;
            if (--atos_mouse_left == 0)
                call_mousevec(atos_mouse);
            continue;
        }
        if (b >= 0xf8 && b <= 0xfb) {	/* relative mouse position report */
            atos_mouse[0] = (SBYTE)b;
            atos_mouse_left = 2;
            continue;
        }
        kbd_int(b);			/* keyboard scancode */
    }
}

/*
 * atos_rw - sector I/O through the host
 *
 * The world's block layer calls this instead of talking to ACSI/IDE/SCSI.  It
 * is the only place where the world's GEMDOS meets storage, so the host decides
 * what the world's C: actually is (a disk image file, a real partition, later a
 * host-drive translator).  Keeping it at sector level also means EmuTOS's own
 * partition scan, BPB handling and FAT code stay untouched - and that the world
 * never mounts the ATOS-booted partition twice with two independent caches.
 */
WORD atos_rw(UWORD rw, ULONG sector, UWORD count, UBYTE *buffer)
{
    if (rw == 0) {			/* read */
        if (atos_host->read_sectors == NULL)
            return EREADF;
        return atos_host->read_sectors(sector, count, buffer);
    }
    if (rw == 1) {			/* write */
        if (atos_host->write_sectors == NULL)
            return EWRPRO;
        return atos_host->write_sectors(sector, count, buffer);
    }
    return EINVFN;
}

/*
 * atos_disk_init - the world's disk is unit 2 (ACSI 0)
 *
 * EmuTOS numbers physical units per bus: 0-1 floppies, 2-9 ACSI, 10-17 SCSI,
 * 18-25 IDE.  With CONF_WITH_ACSI=0 the bus code is gone, so the ATOS build
 * reuses the ACSI numbering for the host disk and marks the unit here; the
 * partition scan then reads sector 0 through atos_rw() like any other disk.
 */
void atos_disk_init(void)
{
    if (atos_host->disk_sectors == 0)
        return;			/* no disk: the world boots without C: */
    units[2].valid = 1;
    units[2].size = atos_host->disk_sectors;
    units[2].psshift = 9;	/* 512-byte sectors */
    units[2].last_access = 0;
    units[2].features = 0;
    units[2].status = 0;
}

LONG atos_disk_info(ULONG *blocks, ULONG *blocksize)
{
    if (atos_host->disk_sectors == 0)
        return EINVFN;
    *blocks = atos_host->disk_sectors;
    *blocksize = 512;
    return E_OK;
}

/*
 * atos_tick - one ATOS tick (50 Hz) for the world
 *
 * Mirrors what bios/vectors.S does on real hardware, without the MFP:
 *   _hz_200 counts 200 Hz units (4 per host tick),
 *   frclock/vbclock count frames (50 Hz),
 *   the _vblqueue handlers run once per frame,
 *   etv_timer runs at 50 Hz and receives the tick length in ms (20), exactly
 *   like bios/vectors.S pushes _timer_ms before calling it.
 * The host calls this from its Timer C; nothing here touches ATOS hardware.
 */
void atos_tick(void)
{
    int i;

    hz_200 += 4;

    if (vblsem < 0)
        return;

    ++frclock;
    ++vbclock;

    /* VBL queue: array of function pointers, NULL terminated. */
    if (vblqueue != NULL) {
        for (i = 0; i < 8; ++i) {
            PFVOID fn = vblqueue[i];
            if (fn == NULL)
                break;
            ((void (*)(void))fn)();
        }
    }

    /* Program timer: TOS calls it once per frame with the tick length. */
    if (etv_timer != NULL)
        etv_timer(20);

    /* Input: one poll per frame (20 ms) is the same latency the IKBD has. */
    atos_ikbd_poll();
}
