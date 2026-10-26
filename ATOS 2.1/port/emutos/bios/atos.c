/*
 * atos.c - machine layer for the ATOS "TOS world" (MACHINE_ATOS)
 *
 * This is the lowest layer of EmuTOS: the only place that talks to the host.
 * It replaces bios/screen.c+bios/mfp.c+bios/ikbd.c+... for the world build.
 * Stage 1 covers the screen (mode info, framebuffer base, palette) and the
 * entry point; timer/VBL and IKBD bytes come next.
 *
 * Copyright (C) 2026 The ATOS project.  GPL-2.0-or-later, like EmuTOS.
 */

#include "emutos.h"
#include "atos.h"
#include "tosvars.h"
#include "lineavars.h"
#include "biosdefs.h"

/* _vbclock has no C declaration in EmuTOS (only the asm uses it): the TOS
   sysvar lives in bios/lineavars.S. */
extern volatile LONG vbclock;

const atos_host_t *atos_host = NULL;

/* EmuTOS keeps the screen geometry in these (bios/lineavars.S, tosvars.ld). */
void atos_world_init(const atos_host_t *host)
{
    atos_host = host;

    if (host == NULL) {
        /* No host: a safe mono default so a mis-built image still boots far
           enough to say something instead of dereferencing NULL. */
        v_bas_ad = (UBYTE *)0;	/* nothing to draw on */
        V_REZ_HZ = 640;
        V_REZ_VT = 400;
        v_planes = 1;
        sshiftmod = 2;		/* ST high */
        return;
    }

    v_bas_ad = host->screen;
    V_REZ_HZ = host->hz_rez;
    V_REZ_VT = host->vt_rez;
    v_planes = host->planes;
    /* 8 pixels per byte per plane: ATOS hands the world ST-style planar or
       mono memory, never chunky. */
    v_lin_wr = (UWORD)((host->hz_rez / 8u) * host->planes);
    sshiftmod = (host->planes >= 4u) ? 0 : 2;
}

/* Called by screen_get_current_mode_info() in bios/screen.c for MACHINE_ATOS.
   This is what lineainit() uses to derive v_planes/V_REZ_HZ/V_REZ_VT and the
   VDI's line width; before it returns sensible numbers every VDI call draws
   into a zero-width screen. */
void atos_get_current_mode_info(UWORD *planes, UWORD *hz_rez, UWORD *vt_rez)
{
    if (atos_host == NULL) {
        *planes = 1;
        *hz_rez = 640;
        *vt_rez = 400;
        return;
    }
    *planes = atos_host->planes;
    *hz_rez = atos_host->hz_rez;
    *vt_rez = atos_host->vt_rez;
}

/*
 * atos_machine_detect - replace the hardware probing of machine_detect()
 *
 * There is no hardware to detect: the host tells us the memory size and the
 * screen.  EmuTOS's own detection would read Shifter/TT-RAM registers that
 * belong to ATOS, so it must not run at all.
 */
void atos_machine_detect(void)
{
    if (atos_host == NULL)
        return;
    /* The world's RAM is one contiguous block handed over by ATOS.  GEMDOS
       takes its pool from phystop; TT-RAM stays off (ramvalid = 0). */
    phystop = (UBYTE *)(ULONG)(atos_host->ram_bytes);
    ramvalid = 0;
}

/*
 * atos_tick - one ATOS tick (50 Hz) for the world
 *
 * Mirrors what bios/vectors.S does on real hardware, without the MFP:
 *   _hz_200 counts 200 Hz units (4 per host tick),
 *   _frclock/_vbclock count frames (50 Hz),
 *   etv_timer runs at 50 Hz and receives the tick length in ms (20),
 *   the _vblqueue handlers run once per frame.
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
}
