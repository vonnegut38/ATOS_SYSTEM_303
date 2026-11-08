/*
 * atos.c - machine layer for the ATOS "TOS world" (MACHINE_ATOS)
 *
 * The world is EmuTOS built without Atari hardware: it runs inside ATOS and
 * gets its "hardware" from the host table (include/atos.h).  This file is the
 * whole bottom layer: screen geometry and framebuffer, machine detection, the
 * tick plumbing and sector I/O.  Nothing here touches an ATOS device.
 *
 * Copyright (C) 2026 The ATOS project.  GPL-2.0-or-later, like EmuTOS.
 */

#include "emutos.h"
#include "atos.h"
#include "tosvars.h"
#include "lineavars.h"
#include "biosdefs.h"
#include "ikbd.h"
#include "disk.h"
#include "gemerror.h"

#ifdef MACHINE_ATOS_THREAD
/* Bring-up breadcrumb: 0x3F00-0x3F1F belongs to the world (memory map doc), so
   a word here proves the thread build reached its own machine layer even when
   nothing else can be trusted yet.  No stdint.h in this file: plain casts. */
#define ATOS_THREAD_MARK(addr, value) \
    (*((volatile unsigned short *)(unsigned long)(addr)) = (unsigned short)(value))
#else
#define ATOS_THREAD_MARK(addr, value) ((void)0)
#endif
#include <stdarg.h>
#include "doprintf.h"
#include "vectors.h"

/* _vbclock has no C declaration in EmuTOS (only the asm uses it): the TOS
   sysvar lives in bios/lineavars.S. */
extern volatile LONG vbclock;

/* Catch-up bound for pending ticks: one second of them.  A world that was
   parked (or a host that stormed) must not run 10 000 VBL queues in a row. */
#define TICKS_MAX_CATCHUP 50u

#ifdef ATOS_SELFTEST
/* Diagnostic breadcrumbs: each hook leaves a counter in RAM, so one memory
   read tells which of them actually ran.  Read atos_marks[] from the map. */
volatile ULONG atos_marks[8];

void atos_mark(ULONG slot, ULONG value)
{
    if (slot < 8u)
        atos_marks[slot] = value;
}
#endif

void atos_get_current_mode_info(UWORD *planes, UWORD *hz_rez, UWORD *vt_rez)
{
    *planes = (UWORD)atos_host->planes;
    *hz_rez = (UWORD)atos_host->hz_rez;
    *vt_rez = (UWORD)atos_host->vt_rez;
}

/*
 * atos_screen_init_mode - screen_init_mode() for the world
 *
 * No monitor to detect and no Shifter to program: the host froze the world's
 * resolution when it created the surface (640x400x1 for the mono world).
 */
void atos_screen_init_mode(void)
{
    ATOS_THREAD_MARK(0x3F12u, 0xA712u);	/* screen_init_mode entered */
#ifdef MACHINE_ATOS_THREAD
    *((volatile unsigned short *)0x11000u) = 0xC1DEu;	/* screen_init_mode */
#endif
#ifdef ATOS_SELFTEST
    atos_mark(1, 0x41544f32ul);		/* "ATO2": screen_init_mode */
#endif
    vblsem = 0;			/* VBL queue enabled */
#ifdef MACHINE_ATOS_THREAD
    /*
     * The real screen_init_mode() also installs the VBL/HBL handlers; the ATOS
     * branch returned before that, so the world had no vertical blank and its
     * 200 Hz clock never advanced - it stopped right after this function,
     * inside a vsync loop (boot_stage stayed at 2).  When the world owns the
     * machine these are exactly the vectors EmuTOS expects.
     */
#ifndef MACHINE_ATOS_WINDOW
    VEC_VBL = int_vbl;
    VEC_HBL = int_hbl;
#endif
    /* Windowed world: no interrupt of its own reaches it - ATOS's Timer C ISR
       calls consume_ticks(), which runs the VBL work in the world's context. */
    atos_host->consume_ticks = atos_ticks_consume;
#endif
    V_REZ_HZ = (UWORD)atos_host->hz_rez;
    V_REZ_VT = (UWORD)atos_host->vt_rez;
    v_planes = (UWORD)atos_host->planes;
    sshiftmod = (atos_host->planes >= 4u) ? 0 : 2;	/* ST low / ST high */
    atos_host->boot_stage = 2;	/* machine layer done, BIOS running */
#ifdef ATOS_SELFTEST
    atos_selfhost_start_tick();
#endif
}

/*
 * atos_phystop - top of the ST-RAM block the host gave us (exclusive).
 *
 * Used by memconf (bios/memory.S) instead of probing the machine: the world
 * must never size or reconfigure RAM that belongs to ATOS.
 */
ULONG atos_phystop(void)
{
    return (ULONG)atos_host->st_base + (ULONG)atos_host->st_size;
}

/* atos_screen_init_address - the world's framebuffer is ATOS memory. */
void atos_screen_init_address(void)
{
    ATOS_THREAD_MARK(0x3F14u, 0xA713u);	/* screen_init_address entered */
#ifdef MACHINE_ATOS_THREAD
    *((volatile unsigned short *)0x12000u) = 0xC2DEu;	/* screen_init_address */
#endif
    atos_host->boot_stage = 3;		/* framebuffer set up */
#ifdef ATOS_SELFTEST
    atos_mark(2, 0x41544f33ul);		/* "ATO3": screen_init_address */
#endif
    v_bas_ad = atos_host->screen;
    v_lin_wr = (UWORD)((atos_host->hz_rez / 8u) * atos_host->planes);
#ifdef ATOS_STOP_AFTER_SCREEN_ADDR
    /*
     * Definitive stop for the memory-ownership experiment: the world halts HERE,
     * so reading the canaries afterwards cannot mean "not written yet" - every
     * stage up to this point has certainly run.
     */
    for (;;)
        ;
#endif
}

#ifdef MACHINE_ATOS_WINDOW
/*
 * atos_hbl - the HBL handler of TOS: if the interrupted code ran at IPL 0,
 * raise its IPL to 3 so HBL (level 2) stops firing.  With a plain rte the
 * world took one interrupt per scanline at IPL 0 - measured ~40 000/s.
 */
void atos_hbl(void);
__asm__(
    "\t.text\n\t.globl _atos_hbl\n_atos_hbl:\n"
    "\tmove.w d0,-(sp)\n"
    "\tmove.w 2(sp),d0\n"
    "\tand.w #0x0700,d0\n"
    "\tbne.s 1f\n"
    "\tor.w #0x0300,2(sp)\n"
    "1:\tmove.w (sp)+,d0\n"
    "\trte\n");

/*
 * atos_window_take_host_irqs - give the interrupt vectors back to ATOS
 *
 * vecs_init() (called just before machine_detect) pointed every vector at the
 * world's panic handlers.  In the windowed world ATOS owns the chips, so their
 * interrupts must keep reaching ATOS's handlers: autovectors 24..31 and the
 * device vectors 64..255 (MFP and above) are copied back from the host's saved
 * page 0.  Exceptions and traps (2..23, 32..63: bus error, TRAP #1/#13/#14,
 * Line-A/F...) stay the world's.  ATOS's Timer C ISR then delivers the clock
 * through world_tick_isr() -> consume_ticks().
 */
static void atos_window_take_host_irqs(void)
{
    const ULONG *src = atos_host->host_vectors;
    volatile ULONG *autov = (volatile ULONG *)0x60UL;	/* vectors 24..31 */
    volatile ULONG *devv = (volatile ULONG *)0x100UL;	/* vectors 64..255 */
    UWORD i;

    if (src == NULL)
        return;
    for (i = 0; i < 8u; i++)
        autov[i] = src[24u + i];
    for (i = 0; i < 192u; i++)
        devv[i] = src[64u + i];
    /*
     * Except HBL (level 2, vector 26) and VBL (level 4, vector 28).  ATOS runs
     * at IPL 5 and never takes them; its saved vectors point at a ROM stub
     * that spins (bra.s *, 0xE00208).  The world lowers the IPL, so the first
     * Shifter VBL used to land there - measured: vector 28 taken at
     * biosmain+0x19c, then PC stuck at 0xE00208 with only Timer C alive.
     * The world's clock comes from Timer C via consume_ticks, so both are
     * simply acknowledged.
     */
    autov[2] = (ULONG)atos_hbl;	/* TOS behaviour: mask HBL from now on */
    autov[4] = (ULONG)just_rte;
}
#endif

/*
 * atos_machine_detect - replace the hardware probing of machine_detect()
 *
 * There is no hardware to detect.  The world gets two memory blocks from the
 * host: an ST-RAM block (what EmuTOS calls ST-RAM: screen, DMA, Mxalloc(...,0))
 * and an alt-RAM block for its image and TT pool.  EmuTOS's own detection would
 * read Shifter/TT-RAM registers belonging to ATOS, so it must not run at all.
 *
 * NOTE: phystop is EmuTOS's top of ST-RAM and its pool starts at address 0.
 * A world whose ST block does not start at 0 therefore still needs a bmem
 * patch - documented as open in docs/TOSBOX-PLAN-20261025.md.
 */
void atos_machine_detect(void)
{
    ATOS_THREAD_MARK(0x3F10u, 0xA711u);	/* machine_detect entered */
#ifdef MACHINE_ATOS_THREAD
    /*
     * Canary ladder in ST-RAM BELOW the ATOS kernel image (0x20000), so it is
     * outside the kernel BSS that kernel_entry zeroes: each stage writes its own
     * address, and the set of survivors after the run says which stage was the
     * last one before the memory was cleared.
     */
    *((volatile unsigned short *)0x01000u) = 0xC5DEu;
    *((volatile unsigned short *)0x08000u) = 0xC6DEu;
    *((volatile unsigned short *)0x10000u) = 0xC0DEu;
    *((volatile unsigned short *)0x18000u) = 0xC7DEu;
    *((volatile unsigned short *)0x1C000u) = 0xC8DEu;
    *((volatile unsigned short *)0x1F000u) = 0xC9DEu;
    *((volatile unsigned long *)(ATOS_TT_HOST + 0x400UL)) = 0xC0DEC0DEu;
    /* PMMU / address-space state as seen by the world's own code.  Stored in TT
       because writes to low ST-RAM from the world do not land (measured). */
    {
        extern void atos_pmstate(void);
        /* Collected in util/atos_pmstate.S, which carries an explicit .cpu
           68030 (the rest of the world is assembled for the 68000). */
#ifdef ATOS_PMSTATE_PROBE
        atos_pmstate();	/* TC, VBR, SR, TT0, TT1 -> TT 0x03F00410.. */
#endif
    }
#endif
#ifdef MACHINE_ATOS_THREAD
#endif
#ifdef ATOS_SELFTEST
    atos_mark(0, 0x41544f31ul);		/* "ATO1": machine_detect entered */
    atos_selfhost_init();		/* fill the table before anything reads it */
#endif
    /* phystop is the EXCLUSIVE end of ST-RAM - that is EmuTOS's convention
       (with CONF_STRAM_SIZE, memory.S puts the constant straight into
       _phystop) and it matters: getmpb() derives the TPA length as
       memtop - membot, and ffit() rounds a request up to 2/4 bytes.  An odd
       length makes the "largest block" request round past the block, ffit()
       returns NULL and alloc_tpa() dereferences it. */
    phystop = (UBYTE *)(ULONG)(atos_host->st_base + atos_host->st_size);
#ifdef MACHINE_ATOS_WINDOW
    if (atos_host->altram_size != 0) {	/* _ramtop = end of the fast-RAM pool */
        ramtop = (UBYTE *)(atos_host->altram_base + atos_host->altram_size);
        ramvalid = RAMVALID_MAGIC;
    } else
#endif
    if (atos_host->tt_size != 0) {
        ramtop = (UBYTE *)(ULONG)(atos_host->tt_base + atos_host->tt_size);
        ramvalid = RAMVALID_MAGIC;
    } else {
        ramtop = NULL;
        ramvalid = 0;
    }
#ifdef MACHINE_ATOS_WINDOW
    atos_window_take_host_irqs();
#endif
    atos_host->boot_stage = 1;
#ifdef ATOS_STOP_AFTER_MACHINE_DETECT
    for (;;)			/* definitive stop: lower bound of the wipe */
        ;
#endif
}

#ifdef ATOS_MEMSET_TRACE
/* memset trace, see util/memset.S (dest, caller, size of the last 8 calls). */
volatile ULONG memset_ring[8*9];
volatile ULONG memset_ring_n;
/* Last ffit() call: amount, mp, mp->mp_mfl (if mp looks valid), counter. */
volatile ULONG ffit_trace[4];
volatile ULONG ffit_ret[2];	/* last successful return: MD*, MD->m_start */
#endif

#ifdef ATOS_ROMWRITE_GUARD
/* Diagnostic counterpart of the guard in util/memset.S: dest, caller, size. */
volatile ULONG atos_guard[8];
/* Ring buffer of allocator calls: amount, descriptor, m_start (16 entries). */
volatile ULONG atos_ring[48];
volatile ULONG atos_ring_n;
#endif

#ifdef ATOS_SELFTEST
/* Capture buffer for the panic message: dopanic() formats into it under
   ATOS_SELFTEST so the reason can be read from a memory dump. */
char atos_panic_buf[512];
static ULONG atos_panic_len;

static void atos_panic_out(int c)
{
    if (atos_panic_len < sizeof atos_panic_buf - 1u)
        atos_panic_buf[atos_panic_len++] = (char)c;
    atos_panic_buf[atos_panic_len] = '\0';
}

void atos_panic_capture(const char *fmt, void *ap_arg)
{
    va_list ap = (va_list)ap_arg;

    atos_panic_len = 0;
    atos_panic_buf[0] = '\0';
    doprintf(atos_panic_out, fmt, ap);
    kcprintf("%s", atos_panic_buf);	/* still show it, like the original */
}
#endif

/*
 * atos_rw - sector I/O through the host
 *
 * The world's block layer calls this instead of talking to ACSI/IDE/SCSI.  It
 * is the only place where the world's GEMDOS meets storage, so the host decides
 * what the world's C: actually is.  Keeping it at sector level also means
 * EmuTOS's partition scan, BPB handling and FAT code stay untouched.
 */
LONG atos_rw(ULONG rw, ULONG sector, ULONG count, UBYTE *buffer)
{
    /* Only the direction matters here: callers add RW_NOMEDIACH, RW_NORETRIES
       and RW_NOTRANSLATE (getbpb does), which used to fall through to EINVFN -
       measured: the partition scan read LBA 0, the BPB read never arrived. */
    rw &= RW_RW;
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
 * reuses the ACSI numbering for the host disk and marks the unit here.
 */
void atos_disk_init(void)
{
#ifdef ATOS_SELFTEST
    atos_mark(3, 0x41544f34ul);		/* "ATO4": disk_init */
#endif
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
 * Tick plumbing.
 *
 * A host interrupt handler may only call atos_tick_isr(): it counts a tick and
 * nothing else, because at that moment page 0 and the VBR may belong to ATOS.
 * atos_ticks_consume() does the real work (VBL queue, etv_timer, IKBD bytes)
 * and must run in the world's own context.  It mirrors what bios/vectors.S does
 * on hardware, including the vblsem handshake: decrement, skip when negative,
 * restore afterwards.  Without that a slow VBL handler can nest inside itself.
 */
void atos_tick_isr(void)
{
    ++atos_host->pending_ticks;
}

static void atos_ikbd_poll(void)
{
    UBYTE b;

    if (atos_host->ikbd_read == NULL)
        return;

    while (atos_host->ikbd_read(&b, 1ul) > 0) {
        static UBYTE mouse_left;
        static SBYTE mouse[3];

        if (mouse_left != 0) {
            mouse[3 - mouse_left] = (SBYTE)b;
            if (--mouse_left == 0)
                call_mousevec(mouse);
            continue;
        }
        if (b >= 0xf8 && b <= 0xfb) {	/* relative mouse position report */
            mouse[0] = (SBYTE)b;
            mouse_left = 2;
            continue;
        }
        kbd_int(b);			/* keyboard scancode */
    }
}

void atos_ticks_consume(void)
{
    ULONG ticks = atos_host->pending_ticks;
    int i;

    if (ticks == 0)
        return;
    if (ticks > TICKS_MAX_CATCHUP)
        ticks = TICKS_MAX_CATCHUP;
#ifdef ATOS_SELFTEST
    atos_mark(4, atos_host->ticks_taken + ticks);	/* "ticks consumed" */
#endif
    atos_host->pending_ticks -= ticks;
    atos_host->ticks_taken += ticks;

    for (i = 0; i < (int)ticks; ++i) {
        hz_200 += 4;			/* 50 Hz host tick = 4 x 200 Hz units */

        /*
         * frclock counts EVERY frame, before the semaphore test: vsync() waits
         * on frclock to change, so incrementing it only for "VBL enabled" ticks
         * (vblsem == 0) left vsync() spinning forever.  EmuTOS's int_vbl does
         * the same - frclock first, then the semaphore.
         */
        ++frclock;

        if (--vblsem < 0) {		/* same handshake as vectors.S */
            ++vblsem;
            continue;
        }

        ++vbclock;

        if (vblqueue != NULL) {
            int q;
            for (q = 0; q < 8; ++q) {
                PFVOID fn = vblqueue[q];
                if (fn == NULL)
                    break;
                ((void (*)(void))fn)();
            }
        }

        /* Program timer: TOS calls it once per frame with the tick length. */
        if (etv_timer != NULL)
            etv_timer(20);

        atos_ikbd_poll();
        ++vblsem;			/* leave the semaphore as we found it */
    }
}
