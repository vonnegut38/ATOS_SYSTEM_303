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
    /* The world publishes its tick entry here once it is initialized; ATOS
       calls it from Timer C (50 Hz).  Host -> world direction, the only field
       the world writes. */
    void (*tick)(void);
    /* Sector I/O for the world's C: drive.  The world never touches ACSI/IDE:
       ATOS reads and writes the sectors of a disk image (or a real volume) and
       the world's BDOS sees an ordinary block device.  count is in 512-byte
       sectors, the buffer must hold count*512 bytes; both return 0 on success
       or a GEMDOS error (EREADF/EWRPRO/EINVFN). */
    WORD (*read_sectors)(ULONG lba, UWORD count, UBYTE *buffer);
    WORD (*write_sectors)(ULONG lba, UWORD count, UBYTE *buffer);
    ULONG disk_sectors;         /* size of the world's disk in 512-byte sectors */
} atos_host_t;

/*
 * Where the host puts its table.  A fixed address instead of an entry-point
 * argument: the world image is loaded by ATOS, and a fixed slot means no
 * handshake, no ABI negotiation and no "who calls init first" question.  The
 * address sits in ATOS TT-RAM, outside every world image, and is part of the
 * loader contract (documented in docs/TOSBOX-PLAN-20261025.md).
 */
#define ATOS_HOST_ADDR 0x03F00000UL
/* The address is overridable so a self-contained test build can point at a
   table compiled into the image (ATOS_SELFTEST, see bios/atos_selfhost.c). */
/* The object itself (normally the one ATOS puts at ATOS_HOST_ADDR). */
#ifndef ATOS_HOST_OBJ
#define ATOS_HOST_OBJ (*(atos_host_t *)(ATOS_HOST_ADDR))
#endif
#define atos_host (&ATOS_HOST_OBJ)
#ifdef ATOS_SELFTEST
extern atos_host_t atos_selfhost_table;
#endif

void atos_get_current_mode_info(UWORD *planes, UWORD *hz_rez, UWORD *vt_rez);
/* Screen init, called from bios/screen.c for MACHINE_ATOS in place of the
   Shifter/Videl code: geometry, framebuffer base and line width come from the
   host table above. */
void atos_screen_init_mode(void);
void atos_screen_init_address(void);
/* machine layer (bios/machine.c takes the MACHINE_ATOS branch) */
void atos_machine_detect(void);
/* one 50 Hz host tick; called by ATOS Timer C, never by EmuTOS itself */
void atos_tick(void);
/* sector I/O hook for the world's block layer (disk.c) */
WORD atos_rw(UWORD rw, ULONG sector, UWORD count, UBYTE *buffer);
/* Mark the world's disk unit (ACSI 0 = unit 2) so EmuTOS's partition scan sees
   it, and report its geometry.  Called from bus_init()/disk_init_one(). */
void atos_disk_init(void);
LONG atos_disk_info(ULONG *blocks, ULONG *blocksize);
#ifdef ATOS_SELFTEST
/* Test-only: MFP-driven tick source and the synthetic read-only disk. */
void atos_selfhost_start_tick(void);
void atos_selftick_isr(void);
WORD atos_selfdisk_read_sectors(ULONG lba, UWORD count, UBYTE *buffer);
WORD atos_selfdisk_write_sectors(ULONG lba, UWORD count, UBYTE *buffer);
#endif

#endif /* ATOS_H */
