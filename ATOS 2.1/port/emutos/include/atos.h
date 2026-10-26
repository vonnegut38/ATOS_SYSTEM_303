/*
 * atos.h - host interface of the ATOS "TOS world"
 *
 * The world is EmuTOS built with MACHINE_ATOS: no Shifter, no MFP, no IKBD, no
 * DMA.  Everything below VDI/AES/GEMDOS asks the ATOS host through this table
 * instead of touching hardware.  The table is the ONLY coupling between the
 * two: ATOS links the world image separately (EmuTOS is built -mshort, the
 * kernel is not), so the interface uses fixed-width types only and is
 * versioned - never a plain `int`, never a struct layout that depends on the
 * compiler's idea of int.
 *
 * Copyright (C) 2026 The ATOS project.  GPL-2.0-or-later, like EmuTOS.
 */
#ifndef ATOS_H
#define ATOS_H

#include "emutos.h"

#define ATOS_HOST_VERSION 1

typedef struct atos_host {
    UWORD version;              /* ATOS_HOST_VERSION */
    /* The world's screen: ATOS-allocated memory, the world never programs a
       video chip.  Geometry is fixed at world start; resizing the ATOS window
       is a compositor scale, not a mode change. */
    UWORD hz_rez;               /* 640 for the mono world */
    UWORD vt_rez;               /* 400 */
    UWORD planes;               /* 1 = mono, 4 = ST low ... */
    UBYTE *screen;              /* framebuffer base = v_bas_ad */
    ULONG ram_bytes;            /* memory the world may use (GEMDOS pool) */
    /* Called after the world wrote to the framebuffer. */
    void (*flush)(void);
    /* Palette writes (XBIOS Setcolor/Setpalette) go to the window. */
    void (*set_color)(UWORD index, UWORD rgb);
    /* Input: raw IKBD bytes, exactly what the ACIA would deliver, so the
       world's own IKBD parser, kbdvec and mousevec all keep working. */
    WORD (*ikbd_read)(UBYTE *buffer, WORD max);
} atos_host_t;

/* Set by the ATOS loader before the world entry point is called. */
extern const atos_host_t *atos_host;

void atos_world_init(const atos_host_t *host);
void atos_get_current_mode_info(UWORD *planes, UWORD *hz_rez, UWORD *vt_rez);
/* machine layer (bios/machine.c takes the MACHINE_ATOS branch) */
void atos_machine_detect(void);
/* one 50 Hz host tick; called by ATOS Timer C, never by EmuTOS itself */
void atos_tick(void);

#endif /* ATOS_H */
