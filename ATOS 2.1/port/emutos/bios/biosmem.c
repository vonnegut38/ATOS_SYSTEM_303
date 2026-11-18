/*
 *  biosmem.c - dumb bios-level memory management
 *
 * Copyright (C) 2002-2020 The EmuTOS development team
 *
 * Authors:
 *  LVL    Laurent Vogel
 *  VRI    Vincent Rivière
 *
 * This file is distributed under the GPL, version 2 or at your
 * option any later version.  See doc/license.txt for details.
 */

/* #define ENABLE_KDEBUG */
#define DBG_BALLOC 0

#include "emutos.h"
#ifdef MACHINE_ATOS
#include "atos.h"
#endif
#include "biosmem.h"
#include "tosvars.h"
#include "bios.h"
#include "biosext.h"
#include "../vdi/vdistub.h"

#if DBG_BALLOC
static BOOL bmem_allowed;
#endif

/*
 * bmem_init - initialize some memory related variables
 *
 * when TOS is in ROM, the ST RAM is used thus:
 *   0        400       800   end                         v_bas_ad   phystop
 *   +---------+---------+-----+------------------------------+--------+
 *   | vectors | sysvars | BSS | Transient Program Area (TPA) | screen |
 *   +---------+---------+-----+------------------------------+--------+
 * when it is in RAM, the memory map is:
 *   0        400       800        _edata end             v_bas_ad   phystop
 *   +---------+---------+-----------+-----+------------------+--------+
 *   | vectors | sysvars | TEXT+DATA | BSS |       TPA        | screen |
 *   +---------+---------+-----------+-----+------------------+--------+
 *
 * variables and symbols:
 *   UBYTE _etext[]  set by emutos.ld: end of TEXT segment
 *   UBYTE _edata[]  set by emutos.ld: end of DATA segment
 *   UBYTE _bss[]    set by emutos.ld: end of BSS segment
 *   LONG end_os     TOS variable in 0x4fa: end of OS static variables
 *   LONG membot     TOS variable in 0x432: bottom of TPA
 *   LONG memtop     TOS variable in 0x436: top of TPA
 *   LONG phystop    TOS variable in 0x43a: top of ST-RAM
 */
void bmem_init(void)
{
    KDEBUG(("Memory map before balloc() adjustments:\n"));
    KDEBUG(("        _text = %p\n", _text));
    KDEBUG(("       _etext = %p\n", _etext));
    KDEBUG(("        _data = %p\n", _data));
    KDEBUG(("       _edata = %p\n", _edata));
    KDEBUG(("         _bss = %p\n", _bss));
    KDEBUG(("   _endvdibss = %p\n", _endvdibss));
    KDEBUG(("        _ebss = %p\n", _ebss));
    KDEBUG(("       stkbot = %p\n", stkbot));
    KDEBUG(("       stktop = %p\n", stktop));
    KDEBUG(("_end_os_stram = %p\n", _end_os_stram));

    /* Start of available ST-RAM */
#ifdef MACHINE_ATOS
    /*
     * The world does not own the machine's ST-RAM: the host hands it one block
     * (atos_host.st_base/st_size).  Taking membot from _end_os_stram would
     * describe everything from the world's own BSS to the pool end as free,
     * which includes the ATOS kernel in between - the allocator would happily
     * hand that memory out.  Both ends therefore come from the host table.
     */
    membot = (UBYTE *)(ULONG)atos_host->st_base;
    end_os = membot;
    KDEBUG(("       membot = %p (from host)\n", membot));
    memtop = (UBYTE *)(ULONG)(atos_host->st_base + atos_host->st_size);
    KDEBUG(("       memtop = %p (from host)\n", memtop));
#else
    end_os = _end_os_stram;
#ifdef ATOS_EXCL
    /*
     * This RAM-TOS has no GEM desktop, so its own RAM ends near 0x2000 and the
     * first program would load there.  Real TOS (and EmuTOS with its desktop)
     * leave the TPA far higher, and old programs rely on it: SUNNY's depacker
     * computes "header + 0x1C + text_length.w" with a SIGNED word and only
     * gets a sensible address when the program sits above ~0x7000.  Start the
     * TPA at 64 KB like a TOS with GEM would.
     */
    if (end_os < (UBYTE *)0x10000UL)
        end_os = (UBYTE *)0x10000UL;
#endif
    membot = end_os;
    KDEBUG(("       membot = %p\n", membot));

    /* End of available ST-RAM */
    /* The screen buffer will be allocated later */
    memtop = phystop;
    KDEBUG(("       memtop = %p\n", memtop));
#endif

#if CONF_WITH_STATIC_ALT_RAM
    KDEBUG(("_static_altram_start = %p\n", _static_altram_start));
    KDEBUG(("  _static_altram_end = %p\n", _static_altram_end));
#endif

#if DBG_BALLOC
    bmem_allowed = TRUE;
#endif
}



/*
 * Allocate an ST-RAM buffer.
 * This is only allowed before BDOS is initialized.
 *   size: requested size of buffer, in bytes
 *   top: TRUE to get a block at top of memory, FALSE for bottom.
 */
UBYTE *balloc_stram(ULONG size, BOOL top)
{
    UBYTE *ret;

    KDEBUG(("before balloc_stram: membot=%p, memtop=%p\n", membot, memtop));
    KDEBUG(("balloc_stram(%lu, %d)\n", size, top));

#if DBG_BALLOC
    if (!bmem_allowed)
        panic("balloc_stram(%lu) at wrong time\n", size);
#endif

    /* Round the size to a multiple of 4 bytes to keep alignment.
     * Alignment on long boundaries is faster in FastRAM. */
    size = (size + 3) & ~3;

    if (memtop - membot < size)
        panic("balloc_stram(%lu): not enough memory\n", size);

    if (top)
    {
        /* Allocate the new buffer at the top of the ST-RAM */
        memtop -= size;
        ret = memtop;
    }
    else
    {
        /* Allocate the new buffer at the bottom of the ST-RAM */
        ret = membot;
        membot += size;

        /* Rule: Update end_os whenever membot changes */
        end_os = membot;
    }

    KDEBUG(("balloc_stram(%lu, %d) returns %p\n", size, top, ret));
    KDEBUG((" after balloc_stram: membot=%p, memtop=%p\n", membot, memtop));

    return ret;
}

void getmpb(MPB * mpb)
{
#if DBG_BALLOC
    bmem_allowed = FALSE; /* BIOS memory handling not allowed past this point */
#endif
    KDEBUG(("Memory map after balloc() adjustments:\n"));
    KDEBUG(("       membot = %p\n", membot));
    KDEBUG(("       memtop = %p\n", memtop));

    /* Fill out the first memory descriptor */
    themd.m_link = NULL;        /* no next memory descriptor */
    themd.m_start = membot;
    themd.m_length = memtop - themd.m_start;
    themd.m_own = NULL;         /* no owner's process descriptor */

    mpb->mp_mfl = &themd;       /* free list set to initial MD */
    mpb->mp_mal = NULL;         /* allocated list empty */
}
