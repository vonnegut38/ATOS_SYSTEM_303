/*
 * atos.h - host interface of the ATOS "TOS world"
 *
 * The world is EmuTOS built with MACHINE_ATOS: no Shifter, no MFP, no IKBD, no
 * DMA.  Everything below VDI/AES/GEMDOS asks the ATOS host through this table
 * instead of touching hardware.  The table is the ONLY coupling between the
 * two: ATOS links the world image separately (EmuTOS is built -mshort, the
 * kernel is not).
 *
 * ABI RULE, and the reason it is written down here: every function in this
 * table takes and returns ULONG/LONG/pointers only.  A WORD/UWORD argument
 * would be pushed as 2 bytes by the -mshort world and read as 4 by the kernel
 * ABI, so `count` and `buffer` would be fetched from shifted stack slots.  No
 * `int`, no `short`, no enum in this table - ever.
 *
 * Copyright (C) 2026 The ATOS project.  GPL-2.0-or-later, like EmuTOS.
 */
#ifndef ATOS_H
#define ATOS_H

#include "emutos.h"

#define ATOS_HOST_VERSION 2

typedef struct atos_host {
    ULONG version;              /* ATOS_HOST_VERSION */

    /* ---- screen (host -> world) ---------------------------------------- */
    /* ATOS-owned memory; the world never programs a video chip.  Geometry is
       fixed when the world starts; resizing the ATOS window is a compositor
       scale, not a mode change. */
    ULONG hz_rez;               /* 640 for the mono world */
    ULONG vt_rez;               /* 400 */
    ULONG planes;               /* 1 = mono, 4 = ST low ... */
    UBYTE *screen;              /* framebuffer base = v_bas_ad */

    /* ---- memory map (host -> world) ------------------------------------ */
    /* The world does not own the machine's RAM: ATOS hands it two blocks.
       st_base is the ST-RAM block EmuTOS may use as "ST-RAM" (screen, DMA
       buffers, Mxalloc(...,0)); tt_base is the alt-RAM block that holds the
       world image and its TT pool.  Either size may be 0 (no such block). */
    ULONG st_base;
    ULONG st_size;
    ULONG tt_base;
    ULONG tt_size;

    /* ---- output (world -> host) ---------------------------------------- */
    void (*flush)(void);        /* framebuffer changed */
    void (*set_color)(ULONG index, ULONG rgb);   /* palette -> window */
    /* Input: raw IKBD bytes, exactly what the ACIA would deliver, so the
       world's own IKBD parser, kbdvec and mousevec keep working.  Returns the
       number of bytes stored (0 = nothing pending). */
    LONG (*ikbd_read)(UBYTE *buffer, ULONG max);

    /* Sector I/O for the world's C: drive.  count is in 512-byte sectors, the
       buffer must hold count*512 bytes.  Returns 0 or a GEMDOS error
       (EREADF/EWRPRO/EINVFN). */
    LONG (*read_sectors)(ULONG lba, ULONG count, UBYTE *buffer);
    LONG (*write_sectors)(ULONG lba, ULONG count, UBYTE *buffer);
    ULONG disk_sectors;

    /* ---- clock: host -> world ------------------------------------------ */
    /* ATOS never calls into the world from its own interrupt context.  Its
       Timer C ISR only increments pending_ticks (an atomic long add); the
       world consumes them in its own context, so the VBL queue and etv_timer
       never run while the world is parked and page 0 belongs to ATOS. */
    ULONG pending_ticks;        /* +1 per host tick (50 Hz) */

    /* ---- diagnostics: world -> host ------------------------------------ */
    /* One memory read tells you whether the desktop is alive or stuck. */
    ULONG boot_stage;           /* 0=reset 1=machine layer 2=bios 3=gemdos 4=aes 5=desktop */
    ULONG ticks_taken;          /* ticks the world actually consumed */
    ULONG vdi_calls;            /* VDI dispatches */
    ULONG vdi_opcode;           /* last VDI opcode */
    ULONG aes_calls;            /* AES dispatches */
    /* The world publishes its tick consumer here at init; the host calls it in
       the world's own context (the world is the only running context once it
       owns the machine).  Needed because the hardware VBL cannot be relied on:
       with the ATOS video card active no ST vertical blank reaches the CPU -
       measured, _hz_200 stayed at 0 and the world sat in `stop #0x2300`. */
    void (*consume_ticks)(void);
    /* ATOS's 256 vectors as saved by the host before the jump.  The windowed
       world takes the interrupt vectors from here (ATOS keeps every chip). */
    ULONG *host_vectors;
    /* Fast RAM for the world's programs (alt-RAM pool, Mxalloc/TT-flagged PRGs).
       0 = none.  tt_policy 1 = load and Malloc every program in alt-RAM even
       without the PRG header TT flags (speed); 0 = honour the flags (TOS). */
    ULONG altram_base;
    ULONG altram_size;
    ULONG tt_policy;
    /* Directory drive H: - a directory of the ATOS volume served at GEMDOS
       level (bdos/hostfs.c).  NULL = no such drive.  op: see ATOS_FS_*. */
    LONG (*fs)(ULONG op, ULONG a, ULONG b, ULONG c, ULONG d);
} atos_host_t;

/* Host directory drive operations.  Paths are absolute inside the drive
   ("\DIR\FILE.EXT", upper case); the host adds its root and refuses "..". */
#define ATOS_FS_OPEN   1    /* a=path b=mode(0 read)        -> slot >= 0 or error */
#define ATOS_FS_READ   2    /* a=slot b=buffer c=length     -> bytes read          */
#define ATOS_FS_SEEK   3    /* a=slot b=offset c=whence     -> new position        */
#define ATOS_FS_CLOSE  4    /* a=slot                       -> 0                   */
#define ATOS_FS_LIST   5    /* a=dir path b=index c=entry*  -> 0 or ENMFIL         */
#define ATOS_FS_STAT   6    /* a=path c=entry*              -> 0 or EFILNF/EPTHNF  */
#define ATOS_FS_FREE   7    /* c=ULONG[4] (free, total, bps, spc) -> 0             */
#define ATOS_FS_CREATE 8  /* a=path -> slot (new empty file, writable) */
#define ATOS_FS_WRITE  9  /* a=slot b=buf c=len */
#define ATOS_FS_DELETE 10 /* a=path */
#define ATOS_FS_MKDIR  11 /* a=path */
#define ATOS_FS_RMDIR  12 /* a=path */
#define ATOS_FS_RENAME 13 /* a=old b=new */
typedef struct {
    ULONG size;
    ULONG attr;
    ULONG datetime;         /* FAT (date << 16) | time */
    char name[14];          /* "NAME.EXT" */
} atos_fs_entry_t;

/*
 * Where the host puts its table.  A fixed address instead of an entry-point
 * argument: the world image is loaded by ATOS, and a fixed slot means no
 * handshake and no "who calls init first" question.  The address sits in ATOS
 * TT-RAM, outside every world image, and is part of the loader contract
 * (docs/TOSBOX-PLAN-20261025.md).
 */
#define ATOS_HOST_ADDR ((unsigned long)ATOS_TT_HOST)
/* Overridable so a self-contained test build can point at a table compiled
   into the image (ATOS_SELFTEST, see bios/atos_selfhost.c). */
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
/* Top of the ST-RAM block given by the host (exclusive); used by memconf. */
ULONG atos_phystop(void);
void atos_screen_init_address(void);
/* machine layer (bios/machine.c takes the MACHINE_ATOS branch) */
void atos_machine_detect(void);
/* Tick plumbing.  atos_tick_isr() is what a host interrupt handler may call:
   it only counts.  atos_ticks_consume() runs the world's VBL/etv work and must
   be called in the world's own context (with page 0 and VBR belonging to the
   world), with a bound on catch-up. */
void atos_tick_isr(void);
void atos_ticks_consume(void);
/* sector I/O hook for the world's block layer (disk.c) */
LONG atos_rw(ULONG rw, ULONG sector, ULONG count, UBYTE *buffer);
/* Mark the world's disk unit (ACSI 0 = unit 2) so EmuTOS's partition scan sees
   it, and report its geometry.  Called from bus_init()/disk_init_one(). */
void atos_disk_init(void);
LONG atos_disk_info(ULONG *blocks, ULONG *blocksize);
#ifdef ATOS_SELFTEST
/* Test-only: tick source, Shifter setup and the synthetic read-only disk. */
void atos_selfhost_start_tick(void);
void atos_selfhost_init(void);
extern volatile ULONG atos_marks[8];
void atos_mark(ULONG slot, ULONG value);
/* Panic text capture (bios/kprint.c dopanic) for the standalone test. */
extern char atos_panic_buf[512];
struct atos_va;                    /* va_list stays out of this header */
void atos_panic_capture(const char *fmt, void *ap);
void atos_selftick_isr(void);
LONG atos_selfdisk_read_sectors(ULONG lba, ULONG count, UBYTE *buffer);
LONG atos_selfdisk_write_sectors(ULONG lba, ULONG count, UBYTE *buffer);
#endif

#endif /* ATOS_H */
