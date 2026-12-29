/*
 * world.c - loader of the ATOS "TOS world" (EmuTOS with MACHINE_ATOS)
 *
 * The world is a separate image: EmuTOS built with -mshort, so it cannot be
 * linked into the kernel.  ATOS does not start it as the machine's OS (that is
 * what the selftest does); it keeps the machine and gives the world a host
 * table, a screen buffer, sectors, tick counters and IKBD bytes.
 *
 * This file is the FIRST half of that: it loads the image into a fixed TT-RAM
 * block and fills the host table.  Jumping into the world (own page 0, VBR,
 * context switch, preemption from Timer C) is the second half and is not here
 * yet - deliberately, because the loader contract can be verified without the
 * risky part.
 *
 * Everything is at fixed addresses so both sides of the interface - a -mshort
 * image and the kernel - agree without negotiation:
 *
 *   0x03F00000  atos_host_t          (the world reads it; see port/emutos/atos.h)
 *   0x03000000  the world image      (linked for that address)
 *
 * Copyright (C) 2026 The ATOS project.
 */
#include "world.h"
#include <stdint.h>

/* acsi_read_sector() and friends live in include/system.h; the kernel build
   already has -Iinclude. */
#include "system.h"
#include "kernel_fat.h"
#include "kernel_memory.h"
#include "kernel_block.h"
#include "tt_layout.h"
#include "app_abi.h"
#include "prg_scan.h"
#include "st_mirror.h"


/* Fixed addresses of the contract. */
#define WORLD_TABLE_ADDR   (g_tt.host)	/* TT layout: include/tt_layout.h */
#define WORLD_IMAGE_ADDR   (g_tt.win_base)
#define WORLD_IMAGE_MAX    (4u * 1024u * 1024u)
/* Link base of the world's TT part (`.text` in the MACHINE_ATOS_THREAD link).
   The image is a PRG-style blob: 8-byte header (BRA, version, entry) followed
   by the payload that belongs exactly here. */
#define WORLD_TEXT_ADDR    (g_tt.win_text)
/* Window reserved for the world in TT-RAM (see the memory map document). */
#define WORLD_LOW_BSS_START 0x4000u	/* world's .low_stram (linker places it here) */
#define WORLD_LOW_BSS_END   0x8000u	/* linker ASSERT keeps it below 32 KB */
#define WORLD_TT_REQUIRED  (WORLD_TABLE_ADDR + 0x800u - 0x01000000u)	/* ~47.5 MB */
#define WORLD_WINDOW_MIN   (g_tt.win_base)
#define WORLD_WINDOW_MAX   (g_tt.host)
#define WORLD_ALTRAM_BASE  (g_tt.altram_lo)	/* above the image (< 1 MB with BSS) */
#define WORLD_ALTRAM_END   (g_tt.altram_hi)
#define WORLD_TT_SCREEN    (g_tt.screen)	/* 32000 B, below the host table */

/* Screen buffer the world draws into.  In the final design this is a WM
   surface; here it is a static buffer so the loader can be tested alone. */
/* The world's ST-RAM pool (decision 2026-10-27: 2 MB).  It is taken from the
   kernel allocator, not from a hard-coded range: the kernel already owns the
   ST-RAM map, so a fixed window would either collide with its heap or need a
   second bookkeeper.  Allocated lazily, once. */
#define WORLD_ST_POOL_SIZE (2u * 1024u * 1024u)
static uint8_t *world_st_pool;
/* The world's screen lives INSIDE its own ST pool.  Keeping it in the kernel's
   BSS (as before) meant the world wrote and cleared 32 KB at 0x7ED00, which is
   kernel memory: after the handover every kernel diagnostic read back as zero -
   measured.  Pool layout: [0x0000 screen][0x8000 .. free for the world]. */
#define WORLD_SCREEN_BYTES   32000u
#define WORLD_SCREEN_RESERVE 0x8000u	/* screen + alignment, excluded from membot */

/* Mirror of the layout in port/emutos/include/atos.h (version 2).  Kept as a
   plain struct of 32-bit fields: no shorts, no enums - the -mshort world and
   the kernel must see the same offsets. */
typedef struct {
    uint32_t version;
    uint32_t hz_rez, vt_rez, planes;
    uint8_t *screen;
    uint32_t st_base, st_size, tt_base, tt_size;
    void (*flush)(void);
    void (*set_color)(uint32_t index, uint32_t rgb);
    int32_t (*ikbd_read)(uint8_t *buffer, uint32_t max);
    int32_t (*read_sectors)(uint32_t lba, uint32_t count, uint8_t *buffer);
    int32_t (*write_sectors)(uint32_t lba, uint32_t count, uint8_t *buffer);
    uint32_t disk_sectors;
    volatile uint32_t pending_ticks;
    volatile uint32_t boot_stage;
    volatile uint32_t ticks_taken;
    volatile uint32_t vdi_calls, vdi_opcode, aes_calls;
    void (*consume_ticks)(void);
    /* ATOS's own exception/interrupt vectors, as saved by world_enter().  The
       windowed world (MACHINE_ATOS_WINDOW) copies the INTERRUPT vectors back
       from here, so the chips stay ATOS's and only exceptions/traps are the
       world's. */
    uint32_t *host_vectors;
    uint32_t altram_base, altram_size, tt_policy;
    int32_t (*fs)(uint32_t op, uint32_t a, uint32_t b, uint32_t c, uint32_t d);
} world_host_t;

/* Diagnostics readable from a test (and from the BIOS symbol table). */
volatile uint32_t g_world_load_stage;    /* 0 = idle, 1 = table, 2 = image, 3 = ready */
volatile uint32_t g_world_entry;
volatile uint32_t g_world_image_size;
volatile uint32_t g_world_ticks_in;      /* ticks the kernel delivered */
volatile uint32_t g_world_load_reason;   /* 0 = ok; see docs for the codes */
volatile uint32_t g_world_st_largest;    /* largest free ST block when asked */
/* SP + first five frame words recorded by world_trap (system/world_jump.S). */
volatile uint32_t world_trap_frame[6];
volatile uint32_t world_trap_seen;
/* entry, SP, SR and the second argument recorded by world_jump. */
volatile uint32_t world_jump_log[4];
/* TT-RAM available to the world, set by the kernel before world_load(). */
volatile uint32_t g_world_tt_bytes;
volatile uint32_t g_world_running;	/* set only after a successful handover */
volatile uint32_t g_world_load_calls;	/* how many times world_load() was entered */
/* Windowed world as a time-sliced context of the kernel main loop. */
volatile uint32_t g_world_in_slice;	/* 1 while the CPU runs the world (Timer C reads it) */
volatile uint32_t g_world_enabled;	/* world_start() done: the main loop gives it slices */
volatile uint32_t g_world_slices;	/* diagnostics: slices run */
volatile uint32_t world_started;	/* first slice jumps to the entry point */
volatile uint32_t world_kernel_sp, world_saved_sp, world_saved_usp;	/* see world_jump.S */
volatile uint32_t g_world_in_host_call;	/* world is inside a kernel service: no preemption */

/* ATOS page 0, saved while the world owns it (2 KB: vectors + TOS sysvars). */
static uint8_t atos_page0[0x800] __attribute__((aligned(4)));

static void world_flush(void) { }
static void world_set_color(uint32_t index, uint32_t rgb) { (void)index; (void)rgb; }
static int32_t world_ikbd_read(uint8_t *buffer, uint32_t max);
static int32_t world_read_sectors(uint32_t lba, uint32_t count, uint8_t *buffer);
static int32_t world_write_sectors(uint32_t lba, uint32_t count, uint8_t *buffer);
static uint32_t world_disk_sectors(void);
static char world_fs_root[64];	/* root of drive H: on the ATOS volume */
static int32_t world_fs(uint32_t op, uint32_t a, uint32_t b, uint32_t c, uint32_t d);
static void world_fs_init(void);
static void world_mailbox_init(void);
#define WORLD_MAILBOX_ADDR (g_tt.host + 0x600u)
#define WORLD_RUN_MAGIC 0x52554E21u	/* 'RUN!' */
extern volatile uint32_t g_world_runs;
/* \SYSTEM\WORLD.TT present = every world program in fast RAM (tt_policy 1). */
static uint32_t world_tt_policy(void)
{
    uint32_t size = 0; uint8_t attr = 0;
    return kfat_stat_path("\\SYSTEM\\WORLD.TT", &size, &attr) == FAT_FILE_FOUND ? 1u : 0u;
}

/*
 * world_table_build - fill the host table at the fixed address.
 *
 * Memory given to the world: the ST block is the screen area plus its pool,
 * the TT block is the image and its pool.  Sizes are zero when the block does
 * not exist, so the world can tell "no alt-RAM" from "alt-RAM of size 0".
 */
static void world_table_build(void)
{
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;

    t->version = 2;
    t->hz_rez = 640; t->vt_rez = 400; t->planes = 1;
    t->screen = (uint8_t *)(uintptr_t)(world_st_pool ? world_st_pool : 0);
    /* membot starts after the screen: the world must not hand its own
       framebuffer out as free memory. */
    t->st_base = (uint32_t)(uintptr_t)(world_st_pool + WORLD_SCREEN_RESERVE);
    t->st_size = WORLD_ST_POOL_SIZE - WORLD_SCREEN_RESERVE;
    t->tt_base = WORLD_IMAGE_ADDR;
    t->tt_size = 0;                       /* filled in once the size is known */
    t->flush = world_flush;
    t->set_color = world_set_color;
    t->ikbd_read = world_ikbd_read;
    t->read_sectors = world_read_sectors;
    t->write_sectors = world_write_sectors;
    t->disk_sectors = world_disk_sectors();	/* 0 = no C: for the world */
    t->consume_ticks = 0;		/* published by the world, never by us */
    t->host_vectors = (uint32_t *)(uintptr_t)atos_page0;	/* filled by world_enter() */
    /* Fast RAM: the free part of the world's TT window (image below, host
       table above).  The screen lives in TT too: nothing scans it out, the
       kernel composes it into a window, and TF536 ST-RAM is an 8 MHz bus. */
    t->altram_base = WORLD_ALTRAM_BASE;
    t->altram_size = WORLD_ALTRAM_END - WORLD_ALTRAM_BASE;
    t->tt_policy = world_tt_policy();
    t->screen = (uint8_t *)(uintptr_t)WORLD_TT_SCREEN;
    world_fs_init();
    t->fs = world_fs;
    world_mailbox_init();
    t->pending_ticks = 0;
    t->boot_stage = 0;
    t->ticks_taken = 0;
    t->vdi_calls = 0; t->vdi_opcode = 0; t->aes_calls = 0;
    g_world_load_stage = 1;
}

/*
 * world_load - load the world image next to the table.
 *
 * The image is an ATOS-compatible file (8.3 name, FAT cluster chain) that the
 * caller has already located: `first`/`count` describe the byte range in the
 * file that holds the payload, `entry` is where its first instruction is.
 * The kernel only copies sectors - it does not interpret the image.
 */

extern void world_jump(void *entry, void *stack);
extern void world_trap(void);
extern void world_probe(void);

/*
 * world_enter - hand the machine over to the world.
 *
 * Page 0 is copied aside first: the world installs its own vectors and sysvars
 * there and there is no way back yet.  The stack is the top of the world's TT
 * image, which the link guarantees to be inside its own block.
 */
/*
 * world_tick_isr - 50 Hz tick from ATOS's Timer C, forwarded to the world.
 *
 * Runs in interrupt context, so it only bumps the counter and calls the world's
 * consumer: the world is the only running context once it owns the machine, and
 * its own handlers (VBL queue, etv_timer) have to run for its clock to advance.
 * The hardware VBL cannot be used for this - with the ATOS video card active no
 * ST vertical blank reaches the CPU (measured: _hz_200 stayed 0).
 */
void world_tick_isr(void)
{
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;

    /* "Image loaded" is not "world is running": page 0, VBR and the world's own
       handlers only belong to it after world_enter(), so the flag is set there
       and nowhere else. */
    if (!g_world_running)
        return;
    ++t->pending_ticks;
    /* The consumer is world code (VBL queue, etv_timer): it may only run while
       page 0 and the CPU are the world's, i.e. inside a slice.  Outside one the
       ticks just accumulate and are caught up at the next slice. */
    if (g_world_in_slice && !g_world_in_host_call && t->consume_ticks != 0)
        t->consume_ticks();
}

int world_enter(void)
{
    uint32_t i;
    uint8_t *p0 = (uint8_t *)0;

    if (g_world_load_stage != 3u || g_world_entry == 0u)
        return -1;			/* nothing loaded: refuse to jump */

    for (i = 0; i < sizeof atos_page0; ++i)
        atos_page0[i] = p0[i];

    /*
     * Page 0 still holds ATOS's exception vectors.  Until the world installs
     * its own (vecs_init runs later), any fault in the first instructions is
     * handled by an ATOS handler that jumps into the BIOS ROM error loop -
     * measured: PC ended at 0x00E00208 and the world never reached its machine
     * layer.  Pointing every vector at a self-loop makes the failure visible
     * in the debugger instead of hiding it in the BIOS.
     */
    {
        uint32_t *vec = (uint32_t *)0;

        /*
         * Interrupts MUST be masked while the vector table is rewritten: the
         * table lives at address 0 and is exactly what the CPU consults when an
         * interrupt arrives.  With SR=0x2500 (as it was) an interrupt during the
         * loop jumped through a half-written vector and the kernel's own fault
         * handler halted the machine - measured PC=0x54E48, SR=0x2500.
         */
        __asm__ __volatile__("move.w #0x2700,%%sr" ::: "memory");
        /* 0x3F00 sits in the world's reserved low area, below its .low_stram
           and above the BIOS's variables: a safe place for a trap stub. */
        /*
         * Start at 0x8, not 0x0: on Atari hardware the first two longs are
         * routed to the ROM and writing them raises a bus error (the same rule
         * that makes TOS's vector table begin at offset 8).  Writing them cost
         * a kernel fault at 0x54E4C with a0=4 - measured.
         *
         * The stub is kernel code (world_trap), not a byte pattern in the
         * world's low area: executing from 0x3F00 faulted too.
         */
        /*
         * Only the EXCEPTION vectors (2..31, addresses 0x08..0x7F).  Pointing
         * the interrupt vectors at the trap too made the very first VBL look
         * like a crash: the first frame captured was an interrupt taken inside
         * world_load with SR=0x2000 - measured, and it stopped the handover
         * before the jump.  The world installs its own handlers for the rest.
         */
        for (i = 2; i < 32u; ++i)
            vec[i] = (uint32_t)(uintptr_t)world_trap;
    }

#ifdef WORLD_PROBE_KERNEL
    g_world_running = 1;
    world_jump((void *)(uintptr_t)world_probe,
               (void *)(uintptr_t)WORLD_TEXT_ADDR);	/* experiment: kernel target */
#else
    g_world_running = 1;
    world_jump((void *)(uintptr_t)g_world_entry,
               (void *)(uintptr_t)(WORLD_TEXT_ADDR + g_world_image_size - 16u));
#endif
    return 0;				/* not reached */
}

int world_load(const char *name)
{
    const char *path = name ? name : g_tt.world_img;
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;
    uint8_t hdr[32];
    uint8_t attr = 0;
    uint32_t size = 0, got = 0;
    uint32_t entry, base, end;

    ++g_world_load_calls;
    g_world_entry = 0;
    g_world_image_size = 0;
    g_world_load_stage = 0;
    g_world_load_reason = 0;

    /*
     * The image and the table live at fixed addresses, so the machine must have
     * TT-RAM that actually covers them: the window ends at 0x03F00800 (table +
     * its padding).  A 4 MB TT machine (0x01000000-0x01400000) cannot host this
     * layout at all - refusing is honest, pretending to load is not.
     */
    if (!g_tt.profile) {
        g_world_load_reason = 8;		/* no TT-RAM: refuse to start */
        g_world_load_stage = 1;
        return -1;
    }
    world_table_build();

    /* 2 MB of ST-RAM for the world's programs (screen, DMA, Mxalloc(...,0)). */
    if (world_st_pool == 0)
        world_st_pool = kmem_alloc(WORLD_ST_POOL_SIZE, 256u, KMEM_OWNER_KERNEL, 0u, 0);
    if (world_st_pool == 0) {
        g_world_load_reason = 7;		/* no ST-RAM pool for the world */
        return -1;
    }
    world_table_build();			/* publish base/size of the pool */

    if (kfat_stat_path(path, &size, &attr) != FAT_FILE_FOUND || size < 32u) {
        g_world_load_reason = (size < 32u && size != 0u) ? 2u : 1u;
        g_world_load_stage = 2;
        return -1;
    }
    g_world_load_stage = 2;

    /* Header only: an Atari OS header is 28 bytes and carries the load address
       (+8 os_beg) and the entry point (+4 reseth).  Reading it first is what
       lets the image decide where it goes while nothing has been written yet. */
    if (kfat_read_path_at(path, 0, hdr, sizeof hdr, &got) != FAT_FILE_FOUND ||
        got < 16u) {
        g_world_load_reason = 1;
        return -1;
    }
    entry = ((uint32_t)hdr[4] << 24) | ((uint32_t)hdr[5] << 16) |
            ((uint32_t)hdr[6] << 8) | (uint32_t)hdr[7];
    base  = ((uint32_t)hdr[8] << 24) | ((uint32_t)hdr[9] << 16) |
            ((uint32_t)hdr[10] << 8) | (uint32_t)hdr[11];
    end   = ((uint32_t)hdr[12] << 24) | ((uint32_t)hdr[13] << 16) |
            ((uint32_t)hdr[14] << 8) | (uint32_t)hdr[15];

    if (base < WORLD_WINDOW_MIN || base >= WORLD_WINDOW_MAX || (base & 3u)) {
        g_world_load_reason = 3;		/* load address outside the window */
        return -1;
    }
    if (base + size > WORLD_WINDOW_MAX) {
        g_world_load_reason = 4;		/* image would run past the window */
        return -1;
    }
    if (end != 0u && end < base)
        g_world_load_reason = 5;		/* header contradicts itself */
    else if (entry < base || entry >= base + size || (entry & 1u))
        g_world_load_reason = 6;		/* entry not inside the image */
    if (g_world_load_reason != 0u)
        return -1;

    /*
     * Load STRAIGHT to the address the header asks for.  The first version
     * staged the file at WORLD_IMAGE_ADDR and copied it up to `base`, which
     * overlaps (base = staging + 0x800) and corrupted the source while copying
     * it - the kernel died inside its own moveb loop.  Reading the file
     * twice (32-byte header, then the whole image) costs one extra FAT walk
     * and removes the staging copy entirely.
     */
    if (kfat_read_path_at(path, 0, (void *)(uintptr_t)base, size, &got) != FAT_FILE_FOUND ||
        got != size) {
        g_world_load_reason = 9;		/* read failed or short */
        return -1;
    }

    g_world_entry = entry;
    g_world_image_size = size;
    t->tt_base = base;
    t->tt_size = size;

    /* The low part of the world (sysvars below 0x800 are page 0, the rest is
       .low_stram BSS) is not in the file.  ATOS keeps 0x800-0x3E60 for the BIOS
       and the world's low area starts at 0x4000. */
    { extern void *memset(void *, int, unsigned long);
      memset((void *)(uintptr_t)WORLD_LOW_BSS_START, 0,
             WORLD_LOW_BSS_END - WORLD_LOW_BSS_START); }

    g_world_load_stage = 3;
    return 0;
}


/*
 * ---- the world as a time slice of the kernel main loop ------------------
 *
 * Page 0 (vectors + TOS sysvars, 0x008..0x7FF) belongs to whoever runs: the
 * kernel and the world each have their own copy and the switch swaps them.
 * 0x000..0x007 is ROM on Atari hardware and is never touched.  The world's
 * interrupt vectors are refreshed from the kernel's copy on every switch, so a
 * driver that installs a vector later (MIDI.SYS...) still gets its interrupts
 * while the world runs.  HBL (26) and VBL (28) stay the world's own: the
 * kernel never takes them (it runs at IPL 5+), its saved vectors point at a
 * ROM spin loop.
 */
static uint8_t world_page0[0x800] __attribute__((aligned(4)));

/* The swaps run with interrupts masked and copy ~2 KB through the slow ST
 * bus; one IKBD byte arrives every 1.28 ms, so the ACIA overran and the
 * input module dropped mouse motion ("jumpy pointer", measured 11.11: 8 % of
 * the IKBD bytes with OVRN while idle on the desktop).  Take a waiting byte
 * into the kernel's IKBD ring every 64 longs. */
extern void kernel_ikbd_irq_capture(void);
/* 2040 bytes (0x008-0x7FF): 63 blocks of 32 bytes by movem, then 6 longs.
   The C loop before (one long, a counter test and a branch per long) ran
   from ST-RAM and took most of every world slice: four copies per slice,
   measured in Hatari as ~60 % of the CPU with a TOS program running. */
/* No "register ... __asm__("a0")" variables here: GCC only pins such a
   variable to its register inside the asm statement, and a function call in
   between (kernel_ikbd_irq_capture) may clobber a0/a1 without the compiler
   reloading them.  That corrupted the page-0 copy pointer and ended in a
   kernel panic (bus error reading $FFFFFF29 in page0_copy). */
static void blk_copy32(uint8_t *dst, const uint8_t *src, uint32_t blocks)
{
    const uint8_t *s = src;
    uint8_t *d = dst;
    int32_t n = (int32_t)blocks - 1;
    if (!blocks) return;
    __asm__ __volatile__(
        "1:\tmovem.l (%1)+,%%d1-%%d7/%%a2\n\t"
        "movem.l %%d1-%%d7/%%a2,(%2)\n\t"
        "lea 32(%2),%2\n\t"
        "dbra %0,1b"
        : "+d"(n), "+a"(s), "+a"(d)
        :: "d1", "d2", "d3", "d4", "d5", "d6", "d7", "a2", "cc", "memory");
}

static void page0_copy(uint8_t *dst, const uint8_t *src)
{
    const uint8_t *s = src + 8;
    uint8_t *d = dst + 8;
    unsigned blk;
    for (blk = 0; blk < 63u; blk += 8u) {
        int32_t n = (blk + 8u <= 63u ? 8 : (int32_t)(63u - blk)) - 1;
        __asm__ __volatile__(
            "1:\tmovem.l (%1)+,%%d1-%%d7/%%a2\n\t"
            "movem.l %%d1-%%d7/%%a2,(%2)\n\t"
            "lea 32(%2),%2\n\t"
            "dbra %0,1b"
            : "+d"(n), "+a"(s), "+a"(d)
            :: "d1", "d2", "d3", "d4", "d5", "d6", "d7", "a2", "cc", "memory");
        kernel_ikbd_irq_capture();
    }
    __asm__ __volatile__(
        "move.l (%0)+,(%1)+\n\tmove.l (%0)+,(%1)+\n\tmove.l (%0)+,(%1)+\n\t"
        "move.l (%0)+,(%1)+\n\tmove.l (%0)+,(%1)+\n\tmove.l (%0)+,(%1)+"
        : "+a"(s), "+a"(d) :: "memory");
}

/* Called with interrupts masked, kernel page 0 live. */
void world_page0_to_world(void)
{
    uint32_t *wv = (uint32_t *)(void *)world_page0;
    const uint32_t *kv = (const uint32_t *)(const void *)atos_page0;
    uint32_t i;

    page0_copy(atos_page0, (const uint8_t *)0);
    for (i = 24u; i < 32u; ++i)
        if (i != 26u && i != 28u)
            wv[i] = kv[i];
    blk_copy32((uint8_t *)(wv + 64), (const uint8_t *)(kv + 64), 24u);	/* 0x100-0x3FF */
    page0_copy((uint8_t *)0, world_page0);
}

/* Called with interrupts masked, world page 0 live. */
void world_page0_to_atos(void)
{
    page0_copy(world_page0, (const uint8_t *)0);
    page0_copy((uint8_t *)0, atos_page0);
}

extern void world_run_slice(void);

/*
 * world_start - make the loaded world runnable as a slice of the main loop.
 * Its first page 0 is the kernel's, with every exception vector pointing at
 * world_trap until the world's own vecs_init() replaces them.
 */
extern volatile uint32_t kernel_timer_ticks;
static uint32_t world_enabled_at;		/* tick of world_start() */
int world_start(void)
{
    uint32_t *wv = (uint32_t *)(void *)world_page0;
    uint32_t i;

    if (g_world_load_stage != 3u || g_world_entry == 0u)
        return -1;
    page0_copy(atos_page0, (const uint8_t *)0);
    page0_copy(world_page0, atos_page0);
    for (i = 2u; i < 32u; ++i)
        wv[i] = (uint32_t)(uintptr_t)world_trap;
    world_started = 0;
    g_world_running = 1;
    g_world_enabled = 1;
    world_enabled_at = kernel_timer_ticks;
    return 0;
}

static int world_prog_running(void);
static void world_kill_try(void);
static int world_prog_launched(void);
static void world_request_timeout(void);
static int world_boost_ok(void);
#define WORLD_BOOST_SLICES 3u
volatile uint32_t g_world_boost_slices;	/* diagnostics: extra slices given by the boost */

static uint8_t *world_surface;
volatile uint32_t g_world_slices_skipped;	/* diagnostics: idle slices not run */
volatile uint32_t g_world_slice_time;	/* diagnostics: time inside slices, 246 units per tick */

/* One slice: the world runs until the next kernel Timer C tick.
 * An idle world - no TOS program running, its window closed - is EmuTOS
 * waiting for events; it gets every 8th slice only.  Before, it took the
 * rest of every tick of the main loop (~50 slices/s, page 0 swapped four
 * times each), whatever the desktop and its applications needed.  A run
 * request (mailbox) or an open window restore every slice at once. */
void world_service(void)
{
    static uint8_t idle_skip;
    if (!g_world_enabled)
        return;
    /* idle = the launcher agent listens (world booted), nothing to run */
    if (world_started && ((volatile uint32_t *)(uintptr_t)WORLD_MAILBOX_ADDR)[4] == WORLD_RUN_MAGIC &&
        !world_prog_running() && world_surface == 0) {
        if (++idle_skip < 8u) { ++g_world_slices_skipped; return; }
        idle_skip = 0;
    }
    world_kill_try();
    world_request_timeout();
    ++g_world_slices;
    {
        extern uint32_t kernel_user_hires_clock(void);
        uint32_t t0 = kernel_user_hires_clock(), k;
        extern void kmmu_leave(void);
        kmmu_leave();   /* programy TOS w oknie: bez drzewa MMU procesu ATOS */
        world_run_slice();
        /* Foreground boost: the TOS window has the focus and its program
           runs - up to WORLD_BOOST_SLICES ticks in a row before the rest of
           the main loop, as long as no key or mouse byte waits (those go
           back to the loop at once, so the pointer stays smooth).  The main
           loop costs ~7 ms per pass on TF536 (kernel code in ST-RAM); with
           one tick per pass the world got about half of the CPU. */
        for (k = 1u; k < WORLD_BOOST_SLICES && world_boost_ok(); ++k) {
            ++g_world_slices; ++g_world_boost_slices;
            world_run_slice();
        }
        g_world_slice_time += kernel_user_hires_clock() - t0;	/* 246 = one 20 ms tick */
    }
}

/*
 * ---- the world's screen in an ATOS window --------------------------------
 *
 * The world draws into its own 640x400 mono buffer (host->screen).  The main
 * loop calls world_present(): a few times a second, and only when the buffer
 * changed, it expands the buffer into a WM client surface the same way the
 * TOS persona does (kgfx_blit_mono through the planar override) and marks it
 * dirty, so the compositor shows the world in a normal decorated window.
 */
#define WORLD_WM_PID     0x7fff0002UL	/* pseudo owner, next to TOS_ASYNC_PID */
#define WORLD_WM_HANDLE  1u
#define WORLD_PAL_PAPER  236u		/* TOS client palette range (tos_prg.c) */
#define WORLD_PAL_INK    237u
#define WORLD_PRESENT_TICKS 4u		/* at most every 4 kernel ticks */
#define WORLD_PRESENT_IDLE_TICKS 10u	/* after 3 presents without a change */
/* Presents in a row that found the screen unchanged.  Input for the world
   (world_ikbd_put) resets it: a key or the mouse usually changes the screen,
   so the next frames are looked at at the full rate. */
static uint8_t world_present_idle;

extern void kernel_wm_set_window(uint32_t pid,uint16_t handle,int16_t x,int16_t y,uint16_t w,uint16_t h);
extern void kernel_wm_set_title(uint32_t pid,uint16_t handle,const char *title);
extern uint8_t *kernel_wm_app_surface(uint32_t pid,uint16_t handle);
extern void kernel_wm_app_dirty(uint8_t *surface,int32_t l,int32_t t,int32_t r,int32_t b);
extern void kgfx_blit_mono(const uint8_t *source,int32_t dx,int32_t dy,int32_t width,int32_t height,
                           int32_t stride,uint8_t ink,uint8_t paper);
extern int kgfx_set_palette(uint8_t index,uint16_t color);
extern uint16_t kvideo_mode_width(void);
extern uint8_t *kgfx_planar_surface_override;
extern uint16_t kgfx_planar_surface_pitch;
extern volatile uint32_t kernel_timer_ticks;

volatile uint32_t g_world_presents;	/* diagnostics: frames pushed to the window */
volatile uint32_t g_world_present_rows;	/* rows expanded in total */
static char world_title[32] = "TOS";	/* tytul okna = nazwa programu (dock, pasek) */
static uint32_t world_present_at;
static uint32_t world_kill_at;			/* when the user closed the window */
#define WORLD_KILL_GIVEUP 1200u			/* ticks: then the window comes back */
static void world_kill_request(int on);
static uint32_t world_kill_poke;
volatile uint32_t g_world_kills_given_up;
static volatile int world_kill_pending;		/* 1: window closed by the user, program running; 2: Pterm0 injected */
volatile uint32_t g_world_window_closed, g_world_window_ended, g_world_kills_asked, g_world_kills_done;
extern void kernel_wm_close_window(uint32_t pid, uint16_t handle);
extern int kernel_wm_client_origin(uint8_t *surface, int32_t *x, int32_t *y);
/* Copy of the world's screen as last shown, in TT-RAM (the kernel's BSS is
   ST-RAM, 8 MHz bus on TF536).  The compare reads all 32000 bytes on every
   present: with a C loop running from ST-RAM it was 35 % of the CPU while a
   TOS program ran (Hatari, 11.11), with this copy, the cmpm scan below and
   the slower rate for an unchanged screen it is ~6 %.  Allocated once. */
static uint8_t *world_shadow;

/* Screen compare for world_present.  The kernel runs from ST-RAM: a C loop
   (load, compare, branch, index, bound) fetched ~26 bytes of code per long
   and the whole compare took two 20 ms ticks per present.  cmpm/dbne is two
   instruction words per long.  Return the index of the first / last long
   that differs, -1 when the buffers are equal.  n <= 65536. */
static int32_t world_scan_first(const uint32_t *a, const uint32_t *b, uint32_t n)
{
    const uint32_t *pa = a;
    const uint32_t *pb = b;
    int32_t cnt = (int32_t)n - 1;
    int32_t hit;
    __asm__ __volatile__(
        "1:\tcmpm.l (%2)+,(%3)+\n\t"
        "dbne %0,1b\n\t"
        "sne %1"
        : "+d"(cnt), "=d"(hit), "+a"(pa), "+a"(pb) :: "cc", "memory");
    if (!(hit & 0xff)) return -1;
    return (int32_t)(n - 1u) - (int32_t)(int16_t)cnt;
}
static int32_t world_scan_last(const uint32_t *a, const uint32_t *b, uint32_t n)
{
    const uint32_t *pa = a + n;
    const uint32_t *pb = b + n;
    int32_t cnt = (int32_t)n - 1;
    int32_t hit, tmp;
    __asm__ __volatile__(
        "1:\tmove.l -(%3),%2\n\t"
        "cmp.l -(%4),%2\n\t"
        "dbne %0,1b\n\t"
        "sne %1"
        : "+d"(cnt), "=d"(hit), "=&d"(tmp), "+a"(pa), "+a"(pb) :: "cc", "memory");
    if (!(hit & 0xff)) return -1;
    return (int32_t)(int16_t)cnt;
}
static void world_copy_longs(uint32_t *d, const uint32_t *s, uint32_t n)
{
    uint32_t *pd = d;
    const uint32_t *ps = s;
    int32_t cnt = (int32_t)n - 1;
    if (!n) return;
    __asm__ __volatile__(
        "1:\tmove.l (%1)+,(%2)+\n\t"
        "dbra %0,1b"
        : "+d"(cnt), "+a"(ps), "+a"(pd) :: "cc", "memory");
}

void world_present(void)
{
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;
    const uint8_t *src;
    uint8_t *saved_override;
    uint16_t saved_pitch;
    uint32_t changed = 0;

    if (!g_world_enabled || !world_started || t->screen == 0)
        return;
    if ((uint32_t)(kernel_timer_ticks - world_present_at) <
        (world_present_idle >= 3u ? WORLD_PRESENT_IDLE_TICKS : WORLD_PRESENT_TICKS))
        return;
    world_present_at = kernel_timer_ticks;
    /* The window lives exactly as long as a program runs (step 4):
       - the user closed it (the WM dropped the surface): end the program;
       - the program ended (the agent reported done): close the window and
         give the focus back to the desktop.
       Boot and the launcher agent's idle screen are never shown. */
    if (world_surface) {
        int32_t ox, oy;
        if (!kernel_wm_client_origin(world_surface, &ox, &oy)) {
            world_surface = 0;
            ++g_world_window_closed;
            if (world_prog_running()) {
                world_kill_pending = 1; world_kill_at = kernel_timer_ticks; ++g_world_kills_asked;
                world_kill_request(1);		/* AES side: Pterm0 at the next AES return */
            }
            return;
        }
        if (!world_prog_running()) {
            extern void kernel_gui_focus_set(uint32_t);
            uint8_t *gone = world_surface;
            world_surface = 0;
            kernel_wm_close_window(WORLD_WM_PID, WORLD_WM_HANDLE);
            (void)gone;
            kernel_gui_focus_set(0u);
            ++g_world_window_ended;
            return;
        }
    }
    if (world_surface == 0 && (!world_prog_launched() || world_kill_pending))
        return;
    if (world_surface == 0) {
        uint16_t sw = kvideo_mode_width();
        int16_t x = (int16_t)(sw > 640u ? (sw - 640u) / 2u : 0u);
        kernel_wm_set_window(WORLD_WM_PID, WORLD_WM_HANDLE, x, 40, 640, 400 + 16);
        kernel_wm_set_title(WORLD_WM_PID, WORLD_WM_HANDLE, world_title);
        world_surface = kernel_wm_app_surface(WORLD_WM_PID, WORLD_WM_HANDLE);
        if (world_surface == 0)
            return;
        { extern void kernel_gui_focus_set(uint32_t); kernel_gui_focus_set(WORLD_WM_PID); }
        (void)kgfx_set_palette(WORLD_PAL_PAPER, 0xFFFu);
        (void)kgfx_set_palette(WORLD_PAL_INK, 0x000u);
        changed = 1;
    }
    src = t->screen;
    if (!world_shadow) {
        world_shadow = (uint8_t *)kmem_alloc(32000u, 16u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1);
        if (!world_shadow)
            return;
        changed = 1;
    }
    {
        /* Only the rows that changed: a blinking cursor or a counter should
           cost one text line, not the whole 640x400 expansion (256 000 px). */
        const uint32_t *s32 = (const uint32_t *)(const void *)src;
        uint32_t *d32 = (uint32_t *)(void *)world_shadow;
        int32_t first = -1, last = -1;
        if (changed) {
            first = 0; last = 399;
        } else {
            int32_t lo = world_scan_first(s32, d32, 8000u);
            if (lo >= 0) {
                first = lo / 20;
                last = world_scan_last(s32, d32, 8000u) / 20;
            }
        }
        if (first >= 0)
            world_copy_longs(d32 + first * 20, s32 + first * 20, (uint32_t)(last - first + 1) * 20u);
        if (first < 0) {
            if (world_present_idle < 255u) ++world_present_idle;
            return;
        }
        world_present_idle = 0;
        saved_override = kgfx_planar_surface_override;
        saved_pitch = kgfx_planar_surface_pitch;
        kgfx_planar_surface_override = world_surface;
        kgfx_planar_surface_pitch = kvideo_mode_width();
        kgfx_blit_mono(world_shadow + first * 80, 0, first, 640, last - first + 1, 80,
                       WORLD_PAL_INK, WORLD_PAL_PAPER);
        kgfx_planar_surface_override = saved_override;
        kgfx_planar_surface_pitch = saved_pitch;
        kernel_wm_app_dirty(world_surface, 0, first, 640, last + 1);
        g_world_present_rows += (uint32_t)(last - first + 1);
    }
    ++g_world_presents;
}


static int world_boost_ok(void)
{
    extern uint32_t kernel_gui_focus_pid(void);
    extern int kernel_ikbd_raw_pending(void);
    return world_surface && !world_kill_pending && world_prog_launched() &&
           kernel_gui_focus_pid() == WORLD_WM_PID && !kernel_ikbd_raw_pending();
}

/*
 * ---- the world's C: ------------------------------------------------------
 *
 * C: of the world is a whole AHDI disk image stored as one file on the ATOS
 * volume (\SYSTEM\TOSDISK.IMG): two FAT drivers must never share one
 * partition, so the world gets its own disk in a container.  EmuTOS sees a
 * normal ACSI disk and does its own partition scan, BPB and FAT.
 *
 * The world calls these from its own slice.  While the kernel's FAT code
 * runs, page 0 is the kernel's and g_world_in_host_call stops world_timer_c
 * from preempting (the main loop must never re-enter the FAT layer).
 */
#define WORLD_DISK_PATH "\\SYSTEM\\TOSDISK.IMG"
volatile uint32_t g_world_disk_reads, g_world_disk_writes, g_world_disk_errors;
volatile uint32_t g_world_disk_log[16];
volatile uint32_t g_world_disk_lasterr[4];	/* rw, lba, count, disk_sectors */	/* first 8 requests: (rw<<31)|lba, count */
volatile uint32_t g_world_disk_peek[16];	/* first 4 reads: state, got, bytes 11..18 */
static fat_cursor_t world_disk_cursor;

#define WORLD_DISK_EXTENTS 64u
#define WORLD_DISK_CHUNK 8u		/* kblock TRANSFER_SECTORS */
static uint32_t world_disk_ext[WORLD_DISK_EXTENTS][2];
static uint32_t world_disk_next;		/* 0 = not mapped: fall back to kfat_*_path */
volatile uint32_t g_world_disk_extents;

static uint32_t world_disk_sectors(void)
{
    uint32_t size = 0, n = 0; uint8_t attr = 0;
    if (kfat_stat_path(WORLD_DISK_PATH, &size, &attr) != FAT_FILE_FOUND)
        return 0;
    world_disk_cursor.valid = 0;
    world_disk_next = 0;
    if (kfat_extents_path(WORLD_DISK_PATH, world_disk_ext, WORLD_DISK_EXTENTS, &n, 0) == FAT_FILE_FOUND)
        world_disk_next = n;
    g_world_disk_extents = world_disk_next;
    return size / 512u;
}

/* Direct sector I/O on the mapped container: one kblock call per extent run. */
static int world_disk_direct(int write, uint32_t lba, uint32_t count, uint8_t *buffer)
{
    uint32_t i, base = 0;
    for (i = 0; i < world_disk_next && count; ++i) {
        uint32_t len = world_disk_ext[i][1];
        if (lba < base + len) {
            uint32_t off = lba - base, n = len - off;
            if (n > count) n = count;
            while (n) {
                uint16_t chunk = (uint16_t)(n > WORLD_DISK_CHUNK ? WORLD_DISK_CHUNK : n);
                int ok = write ? kblock_write(world_disk_ext[i][0] + off, chunk, buffer)
                               : kblock_read(world_disk_ext[i][0] + off, chunk, buffer);
                if (!ok) return 0;
                buffer += (uint32_t)chunk * 512u; off += chunk; lba += chunk; count -= chunk; n -= chunk;
            }
        }
        base += len;
    }
    return count == 0;
}

static inline uint16_t world_sr_mask(void)
{
    uint16_t sr;
    __asm__ __volatile__("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) :: "memory");
    return sr;
}
static inline void world_sr_set(uint16_t sr)
{
    __asm__ __volatile__("move.w %0,%%sr" :: "d"(sr) : "memory");
}

/*
 * Kernel code runs at IPL 5 or above: ATOS never takes HBL/VBL, and with its
 * page 0 live those vectors point at a ROM spin loop.  The world may call in
 * at IPL 0-3 (measured: VBL taken inside the FAT code, PC stuck at 0xE00208),
 * so the call raises the mask to 5 and the caller's SR comes back on leave.
 */
static uint16_t world_host_call_enter(void)
{
    uint16_t sr = world_sr_mask();
    g_world_in_host_call = 1;
    world_page0_to_atos();
    world_sr_set((uint16_t)((sr & 0x0700u) >= 0x0500u ? sr : ((sr & 0xF8FFu) | 0x0500u)));
    return sr;
}

static void world_host_call_leave(uint16_t sr)
{
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;
    (void)world_sr_mask();
    world_page0_to_world();
    g_world_in_host_call = 0;
    world_sr_set(sr);
    /* Ticks that arrived during the call were only counted; catch the world's
       clock up now instead of at the next tick that misses a host call -
       measured: a run of disk I/O froze _hz_200 and timed 1 MB as 0 ticks. */
    if (t->pending_ticks && t->consume_ticks && (sr & 0x0700u) < 0x0600u)
        t->consume_ticks();
}

static int32_t world_read_sectors(uint32_t lba, uint32_t count, uint8_t *buffer)
{
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;
    uint32_t got = 0; enum fat_file_state st; uint16_t sr;

    { uint32_t n = g_world_disk_reads + g_world_disk_writes + g_world_disk_errors;
      if (n < 8u) { g_world_disk_log[2u*n] = lba; g_world_disk_log[2u*n+1u] = count; } }
    if (!buffer || count == 0 || lba >= t->disk_sectors || count > t->disk_sectors - lba) {
        g_world_disk_lasterr[0] = 0; g_world_disk_lasterr[1] = lba; g_world_disk_lasterr[2] = count;
        g_world_disk_lasterr[3] = t->disk_sectors; ++g_world_disk_errors; return -11; }	/* EREADF */
    sr = world_host_call_enter();
    if (world_disk_next) {
        st = world_disk_direct(0, lba, count, buffer) ? FAT_FILE_FOUND : FAT_FILE_IO_FAILED;
        got = count * 512u;
    } else
        st = kfat_read_cursor(WORLD_DISK_PATH, lba * 512u, buffer, count * 512u, &got, &world_disk_cursor);
    world_host_call_leave(sr);
    if (lba >= 2u && g_world_disk_peek[12] == 0u) {	/* first data read */
        g_world_disk_peek[12] = lba; g_world_disk_peek[13] = got | ((uint32_t)st << 24);
        g_world_disk_peek[14] = ((uint32_t)buffer[0]<<24)|((uint32_t)buffer[1]<<16)|((uint32_t)buffer[2]<<8)|buffer[3];
        g_world_disk_peek[15] = ((uint32_t)buffer[32]<<24)|((uint32_t)buffer[33]<<16)|((uint32_t)buffer[34]<<8)|buffer[35];
    }
    if (g_world_disk_reads < 3u) {
        uint32_t k = 4u * g_world_disk_reads;
        g_world_disk_peek[k] = (uint32_t)st; g_world_disk_peek[k+1u] = got;
        g_world_disk_peek[k+2u] = ((uint32_t)buffer[11]<<24)|((uint32_t)buffer[12]<<16)|((uint32_t)buffer[13]<<8)|buffer[14];
        g_world_disk_peek[k+3u] = ((uint32_t)buffer[15]<<24)|((uint32_t)buffer[16]<<16)|((uint32_t)buffer[19]<<8)|buffer[20];
    }
    ++g_world_disk_reads;
    if (st != FAT_FILE_FOUND || got != count * 512u) {
        g_world_disk_lasterr[0] = 2; g_world_disk_lasterr[1] = lba; g_world_disk_lasterr[2] = count;
        ++g_world_disk_errors; return -11; }
    return 0;
}

static int32_t world_write_sectors(uint32_t lba, uint32_t count, uint8_t *buffer)
{
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;
    uint32_t put = 0; enum fat_file_state st; uint16_t sr;

    if (!buffer || count == 0 || lba >= t->disk_sectors || count > t->disk_sectors - lba) {
        g_world_disk_lasterr[0] = 1; g_world_disk_lasterr[1] = lba; g_world_disk_lasterr[2] = count;
        ++g_world_disk_errors; return -10; }		/* EWRITF */
    sr = world_host_call_enter();
    if (world_disk_next) {
        st = world_disk_direct(1, lba, count, buffer) ? FAT_FILE_FOUND : FAT_FILE_IO_FAILED;
        put = count * 512u;
    } else
        st = kfat_write_path_at(WORLD_DISK_PATH, lba * 512u, buffer, count * 512u, &put);
    world_host_call_leave(sr);
    ++g_world_disk_writes;
    if (st != FAT_FILE_FOUND || put != count * 512u) {
        g_world_disk_lasterr[0] = 3; g_world_disk_lasterr[1] = lba; g_world_disk_lasterr[2] = count;
        ++g_world_disk_errors; return -10; }
    return 0;
}


/*
 * ---- input for the world: raw IKBD bytes ----------------------------------
 *
 * The kernel input path asks world_owns_pid() for the pointer/keyboard
 * recipient; when it is the TOS window, events are turned into exactly what the
 * IKBD would send - scancode bytes (bit 7 = release) and 3-byte relative mouse
 * packets - and the world's own parser (atos_ikbd_poll -> kbd_int/mousevec)
 * takes them in its slice.  Mouse: the world starts with the cursor at the
 * screen centre; deltas are sent so its cursor follows the host pointer inside
 * the client area.
 */
extern int kernel_user_keyboard_event(uint32_t *, uint32_t *, uint32_t *, uint32_t *);
extern int kernel_wm_client_origin(uint8_t *surface, int32_t *x, int32_t *y);

#define WORLD_IKBD_RING 256u
static volatile uint8_t world_ikbd_ring[WORLD_IKBD_RING];
static volatile uint32_t world_ikbd_head, world_ikbd_tail;
static int32_t world_mouse_x = 320, world_mouse_y = 200;
static uint32_t world_mouse_buttons;
volatile uint32_t g_world_keys, g_world_mouse_packets;

static int world_ikbd_room(uint32_t n)
{
    return (world_ikbd_tail - world_ikbd_head) + n <= WORLD_IKBD_RING;
}

static void world_ikbd_put(uint8_t b)
{
    world_ikbd_ring[world_ikbd_tail % WORLD_IKBD_RING] = b;
    ++world_ikbd_tail;
    world_present_idle = 0;
}

/* World context (its slice / its tick consumer): only reads the ring. */
static int32_t world_ikbd_read(uint8_t *buffer, uint32_t max)
{
    uint32_t n = 0;
    while (n < max && world_ikbd_head != world_ikbd_tail) {
        buffer[n++] = world_ikbd_ring[world_ikbd_head % WORLD_IKBD_RING];
        ++world_ikbd_head;
    }
    return (int32_t)n;
}

int world_owns_pid(uint32_t pid)
{
    return g_world_enabled && pid == WORLD_WM_PID;
}

/* Keyboard event for the focused TOS window.  1 = consumed, 0 = try later. */
int world_keyboard(void)
{
    uint32_t t = 0, sc = 0, m = 0, c = 0;
    if (!world_ikbd_room(1u))
        return 0;
    if (!kernel_user_keyboard_event(&t, &sc, &m, &c))
        return 0;
    world_ikbd_put((uint8_t)((sc & 0x7Fu) | (t == 2u ? 0x80u : 0u)));
    ++g_world_keys;
    return 1;
}

/* Pointer event over (or captured by) the TOS window, screen coordinates. */
int world_mouse(uint32_t buttons, int32_t x, int32_t y)
{
    int32_t ox = 0, oy = 0, tx, ty, dx, dy;
    uint8_t head;

    if (!world_surface || !kernel_wm_client_origin(world_surface, &ox, &oy))
        return 1;				/* no window yet: drop it */
    tx = x - ox; ty = y - oy;
    tx = tx < 0 ? 0 : tx > 639 ? 639 : tx;
    ty = ty < 0 ? 0 : ty > 399 ? 399 : ty;
    dx = tx - world_mouse_x; dy = ty - world_mouse_y;
    head = (uint8_t)(0xF8u | ((buttons & 1u) ? 2u : 0u) | ((buttons & 2u) ? 1u : 0u));
    if (dx == 0 && dy == 0 && (buttons & 3u) == world_mouse_buttons)
        return 1;
    do {
        int32_t sx = dx > 127 ? 127 : dx < -127 ? -127 : dx;
        int32_t sy = dy > 127 ? 127 : dy < -127 ? -127 : dy;
        if (!world_ikbd_room(3u))
            return 0;
        world_ikbd_put(head);
        world_ikbd_put((uint8_t)(int8_t)sx);
        world_ikbd_put((uint8_t)(int8_t)sy);
        ++g_world_mouse_packets;
        dx -= sx; dy -= sy;
        world_mouse_x += sx; world_mouse_y += sy;
    } while (dx != 0 || dy != 0);
    world_mouse_buttons = buttons & 3u;
    return 1;
}


/*
 * ---- drive H: of the world: a directory of the ATOS volume ----------------
 *
 * The world asks at GEMDOS level (port/emutos/bdos/hostfs.c); paths arrive
 * absolute inside the drive.  The root is world_fs_root (later: the folder of
 * the program the user double-clicked; for now \SYSTEM\WORLD.H or \TOS).
 * Everything outside the root is unreachable: ".." is resolved by the world
 * and refused here again.
 *
 * Writing (step 3) is allowed only when the program's folder says so: a file
 * TOS.CFG next to the program with a line WRITE=1.  Writes stay inside the
 * folder (the same join refuses ".." and absolute escapes).  A file opened for
 * writing is held whole in kernel memory and committed with kfat_save_path()
 * on Fclose: the ATOS FAT writer cannot grow a file in place, and a program
 * that dies half way leaves the old file intact rather than a torn one.
 */
#define WORLD_FS_FILES 16u
#define WORLD_FS_PATH  192u
#define WORLD_FS_WMAX  (8u * 1024u * 1024u)	/* largest file a program may write */
static int world_fs_write_ok;			/* TOS.CFG of the folder: WRITE=1 */
volatile uint32_t g_world_fs_writes, g_world_fs_commits, g_world_fs_denied;
static struct {
    uint8_t used, wr, dirty;
    uint32_t size, pos, cap;
    uint8_t *buf;				/* writable handles: the whole file */
    fat_cursor_t cur;
    char path[WORLD_FS_PATH];
} world_files[WORLD_FS_FILES];
volatile uint32_t g_world_fs_calls, g_world_fs_errors;

typedef struct {			/* = atos_fs_entry_t of the world */
    uint32_t size, attr, datetime;
    char name[14];
} world_fs_entry_t;

static void world_fs_init(void)
{
    uint32_t size = 0, i, n = 0; uint8_t attr = 0;
    char buf[64];
    world_fs_root[0] = 0;
    if (kfat_stat_path("\\SYSTEM\\WORLD.H", &size, &attr) == FAT_FILE_FOUND && size > 0 && size < sizeof buf &&
        kfat_read_path_at("\\SYSTEM\\WORLD.H", 0, buf, sizeof buf - 1, &n) == FAT_FILE_FOUND) {
        for (i = 0; i < n && buf[i] >= ' ' && i < sizeof world_fs_root - 1; ++i)
            world_fs_root[i] = buf[i];
        world_fs_root[i] = 0;
    } else {				/* default sandbox: \TOS (may not exist) */
        world_fs_root[0] = '\\'; world_fs_root[1] = 'T'; world_fs_root[2] = 'O'; world_fs_root[3] = 'S'; world_fs_root[4] = 0;
    }
    for (i = 0; i < WORLD_FS_FILES; ++i) { world_files[i].used = 0; world_files[i].buf = 0; world_files[i].cap = 0; }
    world_fs_write_ok = 0;
}

/* root + inner path into out; 0 = refused (no "..", must start with '\'). */
static int world_fs_join(const char *inner, char *out, uint32_t cap)
{
    uint32_t n = 0, i;
    if (!inner || inner[0] != '\\') return 0;
    for (i = 0; inner[i]; ++i)
        if (inner[i] == '.' && inner[i + 1] == '.') return 0;
    for (i = 0; world_fs_root[i] && n < cap - 1; ++i) out[n++] = world_fs_root[i];
    if (inner[1] == 0) { if (n == 0) out[n++] = '\\'; out[n] = 0; return 1; }
    if (n && out[n - 1] == '\\') --n;
    for (i = 0; inner[i] && n < cap - 1; ++i) out[n++] = inner[i];
    if (inner[i]) return 0;
    out[n] = 0;
    return 1;
}

struct world_list_ctx { uint32_t want, at; world_fs_entry_t *out; const char *match; int found; };

static int world_list_cb(const char *name, uint32_t size, uint32_t attributes, uint32_t datetime, void *context)
{
    struct world_list_ctx *c = (struct world_list_ctx *)context;
    uint32_t i;
    if (c->match) {				/* STAT: look for one name */
        for (i = 0; c->match[i] && name[i] && c->match[i] == name[i]; ++i) ;
        if (c->match[i] || name[i]) return 1;
    } else if (c->at++ != c->want)
        return 1;
    c->out->size = size; c->out->attr = attributes; c->out->datetime = datetime;
    for (i = 0; name[i] && i < 13u; ++i) c->out->name[i] = name[i];
    c->out->name[i] = 0;
    c->found = 1;
    return 0;
}

static void world_fs_drop(uint32_t i)
{
    if (world_files[i].buf)
        (void)kmem_free(world_files[i].buf, KMEM_OWNER_KERNEL);
    world_files[i].buf = 0; world_files[i].cap = 0;
    world_files[i].used = 0; world_files[i].wr = 0; world_files[i].dirty = 0;
}

static int world_fs_grow(uint32_t i, uint32_t need)
{
    uint32_t cap = world_files[i].cap, k;
    uint8_t *nb;
    if (need <= cap) return 1;
    if (need > WORLD_FS_WMAX) return 0;
    if (cap < 16384u) cap = 16384u;
    while (cap < need) cap <<= 1;
    if (cap > WORLD_FS_WMAX) cap = WORLD_FS_WMAX;
    nb = (uint8_t *)kmem_alloc(cap, 4u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1);
    if (!nb) nb = (uint8_t *)kmem_alloc(cap, 4u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 0);
    if (!nb) return 0;
    for (k = 0; k < world_files[i].size; ++k) nb[k] = world_files[i].buf[k];
    if (world_files[i].buf) (void)kmem_free(world_files[i].buf, KMEM_OWNER_KERNEL);
    world_files[i].buf = nb; world_files[i].cap = cap;
    return 1;
}

/* A free slot with path filled in, or -35 (ENHNDL). */
static int32_t world_fs_slot(const char *path, uint32_t size)
{
    uint32_t i, k;
    for (i = 0; i < WORLD_FS_FILES && world_files[i].used; ++i) ;
    if (i == WORLD_FS_FILES) return -35;
    world_files[i].used = 1; world_files[i].wr = 0; world_files[i].dirty = 0;
    world_files[i].size = size; world_files[i].pos = 0;
    world_files[i].buf = 0; world_files[i].cap = 0;
    world_files[i].cur.valid = 0;
    for (k = 0; path[k] && k < WORLD_FS_PATH - 1; ++k) world_files[i].path[k] = path[k];
    world_files[i].path[k] = 0;
    return (int32_t)i;
}

static int32_t world_fs_werr(int r)
{
    if (r == -FAT_WRITE_INVALID) return -34;		/* EPTHNF */
    if (r == -FAT_WRITE_NOT_EMPTY) return -36;
    return -36;						/* EACCDN */
}

static int32_t world_fs_do(uint32_t op, uint32_t a, uint32_t b, uint32_t c)
{
    char path[WORLD_FS_PATH];
    uint32_t i;
    switch (op) {
    case 1: {						/* OPEN */
        uint32_t size = 0; uint8_t attr = 0; int32_t s;
        if (!world_fs_join((const char *)a, path, sizeof path)) return -34;
        if (kfat_stat_path(path, &size, &attr) != FAT_FILE_FOUND) return -33;
        if (attr & 0x10u) return -33;
        if (b != 0) {					/* Fopen for writing */
            if (!world_fs_write_ok || (attr & 0x01u)) { ++g_world_fs_denied; return -36; }
            if (size > WORLD_FS_WMAX) return -36;
        }
        s = world_fs_slot(path, size);
        if (s < 0 || b == 0) return s;
        i = (uint32_t)s;
        world_files[i].wr = 1;
        if (!world_fs_grow(i, size ? size : 1u)) { world_fs_drop(i); return -39; }	/* ENSMEM */
        if (size) {
            uint32_t got = 0;
            if (kfat_read_path_at(path, 0, world_files[i].buf, size, &got) != FAT_FILE_FOUND || got != size) {
                world_fs_drop(i); return -11;		/* EREADF */
            }
        }
        return s;
    }
    case 2: {						/* READ */
        uint32_t got = 0, len = c;
        if (a >= WORLD_FS_FILES || !world_files[a].used) return -37;
        if (world_files[a].pos >= world_files[a].size) return 0;
        if (len > world_files[a].size - world_files[a].pos) len = world_files[a].size - world_files[a].pos;
        if (world_files[a].wr) {
            uint8_t *d = (uint8_t *)b; const uint8_t *q = world_files[a].buf + world_files[a].pos;
            for (got = 0; got < len; ++got) d[got] = q[got];
            world_files[a].pos += len;
            return (int32_t)len;
        }
        if (kfat_read_cursor(world_files[a].path, world_files[a].pos, (void *)b, len, &got,
                             &world_files[a].cur) != FAT_FILE_FOUND) return -11;
        world_files[a].pos += got;
        return (int32_t)got;
    }
    case 3: {						/* SEEK */
        int32_t base, np;
        if (a >= WORLD_FS_FILES || !world_files[a].used) return -37;
        base = c == 0 ? 0 : c == 1 ? (int32_t)world_files[a].pos : (int32_t)world_files[a].size;
        np = base + (int32_t)b;
        if (np < 0 || (uint32_t)np > world_files[a].size) return -64;	/* ERANGE */
        world_files[a].pos = (uint32_t)np;
        return np;
    }
    case 4: {						/* CLOSE */
        int32_t rc = 0;
        if (a >= WORLD_FS_FILES || !world_files[a].used) return -37;
        if (world_files[a].wr && world_files[a].dirty) {
            int r = kfat_save_path(world_files[a].path, world_files[a].buf, world_files[a].size);
            if (r) rc = world_fs_werr(r); else ++g_world_fs_commits;
        }
        world_fs_drop(a);
        return rc;
    }
    case 8: {						/* CREATE: new empty file, writable */
        uint32_t size = 0; uint8_t attr = 0; int r; int32_t s;
        if (!world_fs_write_ok) { ++g_world_fs_denied; return -36; }
        if (!world_fs_join((const char *)a, path, sizeof path)) return -34;
        if (kfat_stat_path(path, &size, &attr) == FAT_FILE_FOUND && (attr & 0x11u)) return -36;
        r = kfat_save_path(path, "", 0);
        if (r) return world_fs_werr(r);
        s = world_fs_slot(path, 0);
        if (s < 0) return s;
        world_files[s].wr = 1;
        if (!world_fs_grow((uint32_t)s, 1u)) { world_fs_drop((uint32_t)s); return -39; }
        return s;
    }
    case 9: {						/* WRITE */
        const uint8_t *q = (const uint8_t *)b; uint8_t *d; uint32_t k, end;
        if (a >= WORLD_FS_FILES || !world_files[a].used) return -37;
        if (!world_files[a].wr) return -36;
        end = world_files[a].pos + c;
        if (end < world_files[a].pos || !world_fs_grow(a, end)) return -36;	/* full / too big */
        d = world_files[a].buf + world_files[a].pos;
        for (k = 0; k < c; ++k) d[k] = q[k];
        world_files[a].pos = end;
        if (end > world_files[a].size) world_files[a].size = end;
        if (c) world_files[a].dirty = 1;
        ++g_world_fs_writes;
        return (int32_t)c;
    }
    case 10: case 11: case 12: {			/* DELETE, MKDIR, RMDIR */
        uint32_t size = 0; uint8_t attr = 0; int r; enum fat_file_state st;
        if (!world_fs_write_ok) { ++g_world_fs_denied; return -36; }
        if (!world_fs_join((const char *)a, path, sizeof path)) return -34;
        if (((const char *)a)[1] == 0) return -36;	/* the sandbox root itself */
        st = kfat_stat_path(path, &size, &attr);
        if (op == 11) {
            if (st == FAT_FILE_FOUND) return -36;
            r = kfat_mkdir_path(path);
        } else {
            if (st != FAT_FILE_FOUND) return op == 10 ? -33 : -34;
            if (op == 10 && (attr & 0x10u)) return -33;
            if (op == 12 && !(attr & 0x10u)) return -34;
            if (attr & 0x01u) return -36;
            for (i = 0; i < WORLD_FS_FILES; ++i)		/* still open: GEMDOS says no */
                if (world_files[i].used) {
                    uint32_t k; for (k = 0; path[k] && path[k] == world_files[i].path[k]; ++k) ;
                    if (!path[k] && !world_files[i].path[k]) return -36;
                }
            r = kfat_delete_path(path);
        }
        return r ? world_fs_werr(r) : 0;
    }
    case 13: {						/* RENAME a -> b */
        char dst[WORLD_FS_PATH]; uint32_t size = 0; uint8_t attr = 0; int r;
        if (!world_fs_write_ok) { ++g_world_fs_denied; return -36; }
        if (!world_fs_join((const char *)a, path, sizeof path)) return -34;
        if (!world_fs_join((const char *)b, dst, sizeof dst)) return -34;
        if (kfat_stat_path(path, &size, &attr) != FAT_FILE_FOUND) return -33;
        if (kfat_stat_path(dst, &size, &attr) == FAT_FILE_FOUND) return -36;
        r = kfat_move_path(path, dst);
        return r ? world_fs_werr(r) : 0;
    }
    case 5: case 6: {					/* LIST, STAT */
        struct world_list_ctx ctx;
        char dir[WORLD_FS_PATH]; const char *leaf = 0;
        if (!world_fs_join((const char *)a, path, sizeof path)) return -34;
        ctx.want = b; ctx.at = 0; ctx.out = (world_fs_entry_t *)c; ctx.match = 0; ctx.found = 0;
        if (op == 6) {				/* parent directory + leaf name */
            uint32_t k, cut = 0;
            for (k = 0; path[k]; ++k) { dir[k] = path[k]; if (path[k] == '\\') cut = k; }
            dir[cut ? cut : 1] = 0; leaf = path + cut + 1; ctx.match = leaf;
            if (kfat_list_path(dir, world_list_cb, &ctx) != FAT_FILE_FOUND) return -34;
            return ctx.found ? 0 : -33;
        }
        if (kfat_list_path(path, world_list_cb, &ctx) != FAT_FILE_FOUND) return -34;
        return ctx.found ? 0 : -49;			/* ENMFIL */
    }
    case 7: {						/* FREE */
        uint32_t *v = (uint32_t *)c, fr = 0;
        (void)kfat_free_clusters(&fr);
        v[0] = fr; v[1] = fr + 1u; v[2] = 512u; v[3] = 8u;
        return 0;
    }
    }
    return -32;						/* EINVFN */
}

static int32_t world_fs(uint32_t op, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    int32_t r; uint16_t sr;
    (void)d;
    ++g_world_fs_calls;
    sr = world_host_call_enter();
    r = world_fs_do(op, a, b, c);
    world_host_call_leave(sr);
    if (r < 0) ++g_world_fs_errors;
    return r;
}


/*
 * ---- run requests: double-click on the ATOS desktop -> program in the world --
 *
 * Mailbox at 0x03F00600 (inside the reserved 2 KB of the host table), read by
 * the agent ATOSRUN.TOS in the world (system/atosrun.c).  A request points
 * drive H: at the program's folder (that folder is the program's whole world:
 * its sandbox) and asks the agent to Pexec H:\NAME.EXT.
 */
typedef struct {
    volatile uint32_t magic, seq, done;
    volatile int32_t rc;
    volatile uint32_t agent;
    volatile uint32_t pad[3];
    char path[128];
    char tail[128];
} world_mailbox_t;
#define WORLD_MAILBOX_T ((world_mailbox_t *)(uintptr_t)WORLD_MAILBOX_ADDR)
volatile uint32_t g_world_runs, g_world_run_refused;

static void world_mailbox_init(void)
{
    world_mailbox_t *mb = WORLD_MAILBOX_T;
    mb->seq = 0; mb->done = 0; mb->rc = 0; mb->agent = 0;
    mb->pad[0] = 0; mb->pad[1] = 0; mb->pad[2] = 0;
    mb->path[0] = 0; mb->tail[0] = 0; mb->tail[1] = 0;
    mb->magic = WORLD_RUN_MAGIC;
}

/* TOS.CFG in the program's folder (world_fs_root): a line WRITE=1 (or
   WRITE=YES/ON) lets the program write inside its folder. */
static int world_folder_writable(void)
{
    char cfg[WORLD_FS_PATH], buf[256];
    uint32_t size = 0, n = 0, i, k;
    uint8_t attr = 0;
    if (!world_fs_join("\\TOS.CFG", cfg, sizeof cfg)) return 0;
    if (kfat_stat_path(cfg, &size, &attr) != FAT_FILE_FOUND || size == 0) return 0;
    if (kfat_read_path_at(cfg, 0, buf, sizeof buf - 1, &n) != FAT_FILE_FOUND) return 0;
    buf[n] = 0;
    for (i = 0; i < n; ++i)
        if (buf[i] >= 'a' && buf[i] <= 'z') buf[i] = (char)(buf[i] - 32);
    for (i = 0; i + 6 < n; ++i) {
        static const char key[] = "WRITE=";
        if (i && buf[i - 1] != '\n' && buf[i - 1] != '\r') continue;	/* line start */
        for (k = 0; key[k] && buf[i + k] == key[k]; ++k) ;
        if (key[k]) continue;
        k = i + 6;
        return buf[k] == '1' || (buf[k] == 'Y' && buf[k + 1] == 'E') || (buf[k] == 'O' && buf[k + 1] == 'N');
    }
    return 0;
}

/* mailbox pad[1] = seq: "end this program" for the world's AES (hostfs.c) */
static void world_kill_request(int on)
{
    world_mailbox_t *mb = WORLD_MAILBOX_T;
    mb->pad[1] = on ? mb->seq : 0;
}

static int world_prog_running(void)
{
    world_mailbox_t *mb = WORLD_MAILBOX_T;
    return mb->magic == WORLD_RUN_MAGIC && mb->seq != mb->done;
}

/* The agent has taken the request (pad[0] = seq just before shel_write):
   only now is the world's screen the program's.  Before that it is the
   world booting or the agent's idle screen - never shown in a window. */
static int world_prog_launched(void)
{
    world_mailbox_t *mb = WORLD_MAILBOX_T;
    return world_prog_running() && mb->pad[0] == mb->seq;
}

/* A request the agent never picked up: the world has no launcher agent
   (a TOS disk without ATOSRUN.PRG / EMUDESK.INF boots into EmuDesk).
   Cancel it instead of leaving "a program runs" forever - that kept the
   window logic waiting and every new double-click was refused. */
#define WORLD_AGENT_WAIT 1500u			/* ticks of 20 ms (~30 s) after boot / the request */
static uint32_t world_req_at;
volatile uint32_t g_world_runs_cancelled;
static void world_request_timeout(void)
{
    world_mailbox_t *mb = WORLD_MAILBOX_T;
    if (!world_prog_running() || mb->pad[0] == mb->seq || mb->agent == WORLD_RUN_MAGIC)
        return;
    if ((uint32_t)(kernel_timer_ticks - world_req_at) < WORLD_AGENT_WAIT)
        return;
    mb->done = mb->seq;
    ++g_world_runs_cancelled;
}

/*
 * Ending a program whose window the user closed.  The world is stopped between
 * slices with its Timer C frame on its own supervisor stack (world_saved_sp:
 * d0-d7/a0-a6, then SR, PC).  If it was interrupted in USER mode inside the
 * running program's TPA, the PC is pointed at a three-word stub "Pterm0":
 * to GEMDOS this is the program calling Pterm0() itself, and the AES cleans up
 * after a GEM program that never called appl_exit (gemshlib sh_ldapp).
 * Anywhere else (the OS, an AES wait, supervisor code) we just try again on
 * the next slice.  The agent then reports done and the window logic settles.
 */
#define WORLD_KILL_STUB (g_tt.host + 0x780u)
static void world_kill_try(void)
{
    const uint8_t *frame;
    uint16_t sr;
    uint32_t pc, sysbase, run, bp, lo, hi;
    uint16_t *stub = (uint16_t *)(uintptr_t)WORLD_KILL_STUB;

    if (!world_kill_pending)
        return;
    if (!world_prog_running()) { world_kill_pending = 0; world_kill_request(0); return; }
    if (world_kill_pending != 1)
        return;					/* Pterm0 on its way: wait for done */
    /* A GEM program asleep in the AES (evnt_multi, form_alert) only comes
       back on an event: give it a Return now and then.  The AES finishes the
       call and the world's trap #2 exit (atos_aes_kill_check) turns the return
       into Pterm0 before the program sees the key. */
    if ((uint32_t)(kernel_timer_ticks - world_kill_poke) > 60u) {
        world_kill_poke = kernel_timer_ticks;
        if (world_ikbd_room(2)) { world_ikbd_put(0x1C); world_ikbd_put(0x9C); }
    }
    if ((uint32_t)(kernel_timer_ticks - world_kill_at) > WORLD_KILL_GIVEUP) {
        /* A GEM program sleeping in evnt_multi never runs its own code, so
           it cannot be stopped from outside safely.  Bring its window back -
           its title now says why - and the user quits it from its own menu,
           like on a real ST. */
        {
            static const char nr[] = " - NOT RESPONDING";
            uint32_t a = 0, b = 0;
            while (world_title[a]) ++a;
            if (a + sizeof nr <= sizeof world_title && !(a > 3 && world_title[a - 1] == 'G' && world_title[a - 2] == 'N'))
                while (nr[b]) world_title[a++] = nr[b++];
            world_title[a] = 0;
        }
        world_kill_pending = 0;
        world_kill_request(0);
        ++g_world_kills_given_up;
        return;
    }
    if (!world_started || !world_saved_sp)
        return;
    frame = (const uint8_t *)(uintptr_t)world_saved_sp + 60;
    sr = *(const uint16_t *)(const void *)frame;
    pc = *(const uint32_t *)(const void *)(frame + 2);
    if (sr & 0x2000u)
        return;					/* supervisor: inside the OS */
    sysbase = *(const uint32_t *)(const void *)(world_page0 + 0x4F2);
    if (sysbase < 0x00E00000u && (sysbase < WORLD_WINDOW_MIN || sysbase >= WORLD_WINDOW_MAX))
        return;
    run = *(const uint32_t *)(uintptr_t)(sysbase + 0x28);	/* OSHEADER.p_run */
    if (!run) return;
    bp = *(const uint32_t *)(uintptr_t)run;
    if (!bp) return;
    lo = *(const uint32_t *)(uintptr_t)bp;
    hi = *(const uint32_t *)(uintptr_t)(bp + 4);
    if (pc < lo || pc >= hi)
        return;					/* not the program's own code */
    if (stub[0] != 0x4267u) {			/* clr.w -(sp); trap #1; bra.s * */
        stub[0] = 0x4267u; stub[1] = 0x4E41u; stub[2] = 0x60FEu;
        {extern uint8_t kernel_cpu_type;
         if (kernel_cpu_type >= 4u)		/* 040/060: CACR has no clear bits */
             __asm__ __volatile__(".word 0xf4f8" ::: "memory");	/* cpusha bc */
         else
             __asm__ __volatile__("dc.l 0x4e7a0002\n\tor.w #0x0808,%%d0\n\tdc.l 0x4e7b0002"
                                  ::: "d0", "memory");	/* movec cacr: clear both caches */
        }
    }
    *(uint32_t *)(uintptr_t)(frame + 2) = WORLD_KILL_STUB;
    /* Served here: withdraw the AES-side request too.  Left set, it killed
       the launcher agent at its own appl_init when the AES restarted it (the
       agent's PC is in the TPA of the then running process), the AES fell
       back to EmuDesk, "done" never came and the EmuDesk screen was all the
       world showed from then on. */
    world_kill_request(0);
    world_kill_pending = 2;			/* no new window until the agent is back */
    ++g_world_kills_done;
}

/* -1 = the world does not take TOS programs (caller uses the old persona). */
/* TOS.CFG next to a program asks for the exclusive (full-screen) ST mode:
   FULLSCREEN=1.  Games that program the ST chips themselves cannot run in
   the window; system/st_excl.c gives them the whole machine.
   (The HOST_PROFILE=STARDUST hand-off of one title to an emulator on the
   host was removed for 2.1-beta1.1: it served a single commercial game.) */
static int world_cfg_ste;			/* last TOS.CFG read had MACHINE=STE */
static int world_cfg_tt;			/* ... TTRAM=1: this program loads into TT-RAM */
static int world_cfg_auto;			/* no TOS.CFG: the profile came from the code */
static int world_cfg_learn;			/* ... and no SLV either: write one after the run */
static char world_slv_path[96];
static uint8_t world_slv_noat[ST_SLV_MAX], world_slv_np;	/* patches read, which had no @address */
static int world_slv_had;				/* the program has an SLV (update it) */
/* Diagnostics of the last automatic profile: 0 window, 1 ST, 2 STE, then
   trap2/aes+vdi/super/hw/ste counts (SYSINFO, tests). */
volatile uint32_t g_world_auto[6];
enum world_launch_mode {
    WORLD_LAUNCH_WINDOW,
    WORLD_LAUNCH_FULLSCREEN
};

/* No TOS.CFG next to the program: decide from its code (include/prg_scan.h).
   Reads the PRG header and TEXT+DATA in 4 KB chunks: all of it up to
   384 KB, else the first and the last 192 KB (a big GEM program keeps its
   AES/VDI bindings in a library at one end; scanning a 1.4 MB word processor
   whole cost a second on every click). */
#define WORLD_SCAN_PART 0x30000u
static void world_scan_range(const char *atos_path, prg_scan_t *sc, uint32_t off, uint32_t end,
                             uint8_t *chunk, uint32_t cap, fat_cursor_t *cur)
{
    uint32_t got;
    while (off < end) {
        uint32_t want = end - off > cap ? cap : end - off;
        got = 0;
        if (kfat_read_cursor(atos_path, off, chunk, want, &got, cur) != FAT_FILE_FOUND || !got) break;
        prg_scan_feed(sc, chunk, got);
        off += got;
        if (got < want) break;
    }
}
static enum world_launch_mode world_launch_auto(const char *atos_path)
{
    static uint8_t chunk[4096];
    static fat_cursor_t cur;
    prg_scan_t sc;
    uint32_t got = 0, len, end, i, dot = 0;
    int tool, prof;
    world_cfg_ste = 0;
    if (kfat_read_path_at(atos_path, 0, chunk, 28u, &got) != FAT_FILE_FOUND || got < 28u ||
        chunk[0] != 0x60u || chunk[1] != 0x1au)
        return WORLD_LAUNCH_WINDOW;			/* not a GEMDOS program: as before */
    len = ((uint32_t)chunk[2] << 24 | (uint32_t)chunk[3] << 16 | (uint32_t)chunk[4] << 8 | chunk[5]) +
          ((uint32_t)chunk[6] << 24 | (uint32_t)chunk[7] << 16 | (uint32_t)chunk[8] << 8 | chunk[9]);
    end = 28u + len;
    prg_scan_init(&sc);
    {uint8_t *p = (uint8_t *)&cur; for (i = 0; i < sizeof cur; ++i) p[i] = 0;}
    if (len <= 2u * WORLD_SCAN_PART)
        world_scan_range(atos_path, &sc, 28u, end, chunk, sizeof chunk, &cur);
    else {
        world_scan_range(atos_path, &sc, 28u, 28u + WORLD_SCAN_PART, chunk, sizeof chunk, &cur);
        sc.have = 0; sc.odd = 0;				/* no pattern across the gap */
        world_scan_range(atos_path, &sc, (end - WORLD_SCAN_PART) & ~1u, end, chunk, sizeof chunk, &cur);
    }
    for (i = 0; atos_path[i]; ++i) if (atos_path[i] == '.') dot = i;
    tool = dot && (atos_path[dot + 1] | 32) == 't' &&
           (((atos_path[dot + 2] | 32) == 'o' && (atos_path[dot + 3] | 32) == 's') ||
            ((atos_path[dot + 2] | 32) == 't' && (atos_path[dot + 3] | 32) == 'p'));
    prof = prg_scan_profile(&sc, tool);
    g_world_auto[0] = (uint32_t)prof; g_world_auto[1] = sc.trap2; g_world_auto[2] = sc.aes + sc.vdi;
    g_world_auto[3] = sc.super_calls; g_world_auto[4] = sc.hw; g_world_auto[5] = sc.ste;
    if (prof == PRG_PROFILE_WINDOW) return WORLD_LAUNCH_WINDOW;
    world_cfg_auto = 1;
    world_cfg_ste = prof == PRG_PROFILE_STE;
    return WORLD_LAUNCH_FULLSCREEN;
}

/* SLV: PROGRAM.SLV next to PROGRAM.PRG - a WHDLoad-like per-program file.
     MODE=ST | STE | WINDOW
     PATCH=<hex>:<hex>     code patch (up to 16 bytes, equal lengths), applied
                           in ST-RAM after the program has unpacked itself
     CACHE=OFF | I | ID    68030 caches for the program, switched on 2 s after
                           it started (it has unpacked by then).  I = the
                           instruction cache: much faster, but only for code
                           that does not modify itself.  ID = also the data
                           cache: only without disk DMA or blitter writes.
     ; comment
   ATOS writes one after the first exclusive run of a program that had
   neither TOS.CFG nor SLV (the mode it chose and what the run showed); the
   next start reads it instead of scanning the code.  TOS.CFG still comes
   first. */
static int world_slv_name(const char *atos_path)
{
    uint32_t i, dot = 0, n = 0;
    for (i = 0; atos_path[i] && i + 5u < sizeof world_slv_path; ++i) {
        world_slv_path[i] = atos_path[i];
        if (atos_path[i] == '.') dot = i;
        else if (atos_path[i] == '\\') dot = 0;
    }
    n = dot ? dot : i;
    if (n + 5u >= sizeof world_slv_path) return 0;
    world_slv_path[n] = '.'; world_slv_path[n + 1] = 'S'; world_slv_path[n + 2] = 'L';
    world_slv_path[n + 3] = 'V'; world_slv_path[n + 4] = 0;
    return 1;
}
static int world_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
/* 1 = read (mode in *full, world_cfg_ste), 0 = no SLV */
static int world_slv_read(enum world_launch_mode *mode)
{
    static char buf[1024];
    uint32_t size = 0, n = 0, i = 0;
    uint8_t attr = 0;
    extern void st_excl_slv_clear(void);
    extern int st_excl_slv_add(const uint8_t *, const uint8_t *, unsigned, uint32_t);
    if (kfat_stat_path(world_slv_path, &size, &attr) != FAT_FILE_FOUND || size == 0) return 0;
    if (kfat_read_path_at(world_slv_path, 0, buf, sizeof buf - 1, &n) != FAT_FILE_FOUND) return 0;
    buf[n] = 0;
    for (i = 0; i < n; ++i) if (buf[i] >= 'a' && buf[i] <= 'z') buf[i] = (char)(buf[i] - 32);
    st_excl_slv_clear();
    world_slv_np = 0;
    world_slv_had = 1;
    *mode = WORLD_LAUNCH_FULLSCREEN; world_cfg_ste = 1;
    for (i = 0; i < n; ) {
        uint32_t e = i;
        while (e < n && buf[e] != '\n' && buf[e] != '\r') ++e;
        if (e - i >= 7u && buf[i] == 'M' && buf[i + 1] == 'O' && buf[i + 4] == '=') {
            const char *v = buf + i + 5;
            if (v[0] == 'W') *mode = WORLD_LAUNCH_WINDOW;
            else { *mode = WORLD_LAUNCH_FULLSCREEN; world_cfg_ste = v[2] == 'E'; }
        } else if (e - i >= 7u && buf[i] == 'C' && buf[i + 1] == 'A' && buf[i + 5] == '=') {
            extern void st_excl_slv_cache(uint32_t cacr);
            const char *v = buf + i + 6;
            if (v[0] == 'I' && e - i >= 8u && v[1] == 'D') st_excl_slv_cache(0x0101u);   /* EI | ED */
            else if (v[0] == 'I') st_excl_slv_cache(0x0001u);                           /* EI */
            else st_excl_slv_cache(0);
        } else if (e - i >= 9u && buf[i] == 'P' && buf[i + 1] == 'A' && buf[i + 5] == '=') {
            uint8_t f[ST_SLV_BYTES], r[ST_SLV_BYTES];
            unsigned nf = 0, nr = 0, half = 0; uint32_t k = i + 6;
            int h, l;
            while (k + 1 < e && (h = world_hex(buf[k])) >= 0 && (l = world_hex(buf[k + 1])) >= 0 && nf < ST_SLV_BYTES)
                { f[nf++] = (uint8_t)(h * 16 + l); k += 2; }
            if (k < e && buf[k] == ':') { ++k; half = 1; }
            while (half && k + 1 < e && (h = world_hex(buf[k])) >= 0 && (l = world_hex(buf[k + 1])) >= 0 && nr < ST_SLV_BYTES)
                { r[nr++] = (uint8_t)(h * 16 + l); k += 2; }
            {   uint32_t at = 0;
                if (k < e && buf[k] == '@') {                  /* @address: found there before */
                    ++k;
                    while (k < e && world_hex(buf[k]) >= 0) at = at * 16u + (uint32_t)world_hex(buf[k++]);
                }
                if (half && nf == nr && nf >= 2u && st_excl_slv_add(f, r, nf, at) == 0)
                    world_slv_noat[world_slv_np++] = at == 0;
            }
        }
        i = e;
        while (i < n && (buf[i] == '\n' || buf[i] == '\r')) ++i;
    }
    return 1;
}
/* After a run with an SLV: a patch that had no @address gets the place it
   was found at, so the next start patches there instead of searching
   ST-RAM (seconds on a 68030 over the ST bus). */
static void world_slv_update(void)
{
    extern st_excl_learned_t g_excl_learned;
    static char in[1024], out[1200];
    uint32_t size = 0, n = 0, i = 0, o = 0, j = 0, need = 0;
    uint8_t attr = 0;
    const st_excl_learned_t *L = &g_excl_learned;
    for (i = 0; i < world_slv_np; ++i) if (world_slv_noat[i] && L->slv_at[i]) need = 1;
    if (!L->valid || !need) return;
    if (kfat_stat_path(world_slv_path, &size, &attr) != FAT_FILE_FOUND || !size) return;
    if (kfat_read_path_at(world_slv_path, 0, in, sizeof in - 1, &n) != FAT_FILE_FOUND) return;
    for (i = 0; i < n && o + 16u < sizeof out; ) {
        uint32_t e = i, k, at_here = 0;
        while (e < n && in[e] != '\n' && in[e] != '\r') ++e;
        if (e - i >= 9u && (in[i] | 32) == 'p' && (in[i + 1] | 32) == 'a' && in[i + 5] == '=') {
            for (k = i; k < e; ++k) if (in[k] == '@') at_here = 1;
            for (k = i; k < e && o < sizeof out - 12u; ++k) out[o++] = in[k];
            if (j < world_slv_np) {
                if (!at_here && world_slv_noat[j] && L->slv_at[j]) {
                    uint32_t v = L->slv_at[j]; int b;
                    out[o++] = '@';
                    for (b = 28; b >= 0; b -= 4) out[o++] = "0123456789ABCDEF"[(v >> b) & 15u];
                }
                ++j;
            }
        } else
            for (k = i; k < e && o < sizeof out - 2u; ++k) out[o++] = in[k];
        i = e;
        while (i < n && (in[i] == '\n' || in[i] == '\r') && o < sizeof out - 1u) out[o++] = in[i++];
    }
    (void)kfat_save_path(world_slv_path, out, o);
}
/* After the first exclusive run: write what was chosen and seen. */
static void world_slv_write(void)
{
    extern st_excl_learned_t g_excl_learned;
    static char t[512];
    uint32_t n = 0;
    const st_excl_learned_t *L = &g_excl_learned;
    #define PUTS(s) do { const char *q_ = (s); while (*q_ && n < sizeof t - 1u) t[n++] = *q_++; } while (0)
    #define PUTN(v) do { char d_[11]; uint32_t v_ = (v); int k_ = 0; \
        do { d_[k_++] = (char)('0' + v_ % 10u); v_ /= 10u; } while (v_ && k_ < 10); \
        while (k_ && n < sizeof t - 1u) t[n++] = d_[--k_]; } while (0)
    if (!L->valid || L->frames < 50u) return;		/* did not really run: learn nothing */
    PUTS("; ATOS SLV 1 - written by ATOS after the first run (edit freely)\r\n");
    PUTS("; MODE=ST | STE | WINDOW, PATCH=<hex>:<hex> (code patch, up to 16 bytes)\r\n");
    PUTS(L->ste ? "MODE=STE\r\n" : "MODE=ST\r\n");
    PUTS("; learned: frames="); PUTN(L->frames);
    PUTS(" dma_sound_frames="); PUTN(L->dma_vbls);
    PUTS(" microwire_polls="); PUTN(L->mw_reads);
    PUTS(" sound_chunks="); PUTN(L->asnd_sent);
    PUTS(L->quit ? " ended=ESC/Alt+F4\r\n" : " ended=itself\r\n");
    PUTS("; mirror: every "); PUTN(L->every_last); PUTS(". VBL at the end, slowed down "); PUTN(L->every_up);
    PUTS(" times\r\n; CACHE=I speeds up programs that do not modify their own code\r\n");
    #undef PUTS
    #undef PUTN
    (void)kfat_save_path(world_slv_path, t, n);
}

static enum world_launch_mode world_launch_config(const char *atos_path)
{
    char cfg[96], buf[256];
    uint32_t i, cut = 0, n = 0, size = 0, k;
    uint8_t attr = 0;
    static const char key[] = "FULLSCREEN=";
    world_cfg_tt = 0;
    for (i = 0; atos_path[i]; ++i)
        if (atos_path[i] == '\\') cut = i;
    if (cut + 9u >= sizeof cfg) return 0;
    for (i = 0; i < cut; ++i) cfg[i] = atos_path[i];
    for (k = 0; "\\TOS.CFG"[k]; ++k) cfg[i++] = "\\TOS.CFG"[k];
    cfg[i] = 0;
    world_cfg_auto = 0;
    world_cfg_learn = 0;
    world_slv_had = 0;
    if (kfat_stat_path(cfg, &size, &attr) != FAT_FILE_FOUND || size == 0) {
        enum world_launch_mode slv = WORLD_LAUNCH_WINDOW, mode;
        if (world_slv_name(atos_path) && world_slv_read(&slv))
            return slv;					/* the program's SLV decides */
        mode = world_launch_auto(atos_path);
        world_cfg_learn = mode == WORLD_LAUNCH_FULLSCREEN && world_slv_path[0];
        world_slv_had = 0;
        return mode;
    }
    if (kfat_read_path_at(cfg, 0, buf, sizeof buf - 1, &n) != FAT_FILE_FOUND) return 0;
    buf[n] = 0;
    for (i = 0; i < n; ++i)
        if (buf[i] >= 'a' && buf[i] <= 'z') buf[i] = (char)(buf[i] - 32);
    world_cfg_ste = 0;
    for (i = 0; i + 11u < n; ++i) {
        static const char mkey[] = "MACHINE=STE";
        if (i && buf[i - 1] != '\n' && buf[i - 1] != '\r') continue;
        for (k = 0; mkey[k] && buf[i + k] == mkey[k]; ++k) ;
        if (!mkey[k]) world_cfg_ste = 1;
    }
    /* TTRAM=1: load the program (and its Mallocs) into the world's fast
       TT-RAM - much faster, but only for programs that need no ST-RAM for
       the screen, DMA or sound (\SYSTEM\WORLD.TT does it for every one). */
    for (i = 0; i + 7u < n; ++i) {
        static const char tkey[] = "TTRAM=";
        if (i && buf[i - 1] != '\n' && buf[i - 1] != '\r') continue;
        for (k = 0; tkey[k] && buf[i + k] == tkey[k]; ++k) ;
        if (!tkey[k] && (buf[i + 6u] == '1' || buf[i + 6u] == 'Y')) world_cfg_tt = 1;
    }
    for (i = 0; i + 11u < n; ++i) {
        if (i && buf[i - 1] != '\n' && buf[i - 1] != '\r') continue;
        for (k = 0; key[k] && buf[i + k] == key[k]; ++k) ;
        if (!key[k] && (buf[i + 11u] == '1' || buf[i + 11u] == 'Y'))
            return WORLD_LAUNCH_FULLSCREEN;
        if (!key[k]) break;
    }
    return WORLD_LAUNCH_WINDOW;
}

int32_t world_request_run(const char *atos_path)
{
    world_mailbox_t *mb = WORLD_MAILBOX_T;
    uint32_t i, cut = 0, n;
    enum world_launch_mode launch = WORLD_LAUNCH_WINDOW;

    /* "C:\..." is the boot volume (same as "\..."); any other drive letter
       (Z: = host folder) is kept and the TOS world reads it through the
       kfat_* routing.  Exclusive full-screen mode boots a RAM-TOS that only
       sees the real disk, so a program elsewhere runs in the window. */
    if (atos_path && (atos_path[0] == 'C' || atos_path[0] == 'c') && atos_path[1] == ':' && atos_path[2] == '\\')
        atos_path += 2;
    world_cfg_tt = 0;
    if (atos_path && atos_path[0] == '\\')
        launch = world_launch_config(atos_path);
    if (launch == WORLD_LAUNCH_FULLSCREEN) {
        extern int32_t st_excl_start(uint32_t, const char *);
        char prg[120];
        prg[0] = 'C'; prg[1] = ':';
        for (i = 0; atos_path[i] && i < sizeof prg - 3u; ++i) prg[2 + i] = atos_path[i];
        prg[2 + i] = 0;
        {   int32_t rc = st_excl_start(2u | (world_cfg_ste ? 0x200u : 0u), prg);
            /* back from the program (0): a first run writes its SLV.  A failure
               of an automatic choice falls back to the window (e.g. no TT-RAM
               for the exclusive mode); FULLSCREEN=1 in TOS.CFG reports it. */
            if (rc >= 0) {
                if (world_cfg_learn) world_slv_write();
                else if (world_slv_had) world_slv_update();
                return rc;
            }
            if (!world_cfg_auto) return rc;
        }
    }

    if (!g_world_enabled || !atos_path || !atos_path[0])
        return -1;
    /* EmuTOS reads tt_policy at every Pexec (bdos/proc.c) */
    ((world_host_t *)(uintptr_t)WORLD_TABLE_ADDR)->tt_policy = world_tt_policy() || world_cfg_tt;
    /* No launcher agent long after the world started: the world cannot run
       programs (see world_request_timeout); the caller uses the TOS persona. */
    if (mb->agent != WORLD_RUN_MAGIC &&
        (uint32_t)(kernel_timer_ticks - world_enabled_at) >= WORLD_AGENT_WAIT)
        return -1;
    if (mb->seq != mb->done) {			/* one program at a time: */
        extern int kernel_wm_activate_pid(uint32_t pid);
        ++g_world_run_refused;			/* show the one that runs */
        if (world_surface) (void)kernel_wm_activate_pid(WORLD_WM_PID);
        return -0x2b1;
    }
    for (i = 0; atos_path[i]; ++i)
        if (atos_path[i] == '\\') cut = i;
    if (!(atos_path[0] == '\\' || (atos_path[1] == ':' && atos_path[2] == '\\')) ||
        cut >= sizeof world_fs_root || i - cut > 13u)
        return -0x2b0;
    /* sandbox: the program's folder becomes drive H: */
    for (i = 0; i < cut; ++i) world_fs_root[i] = atos_path[i];
    world_fs_root[cut ? cut : 0] = 0;
    if (cut == 0) { world_fs_root[0] = '\\'; world_fs_root[1] = 0; }
    for (i = 0; i < WORLD_FS_FILES; ++i) world_fs_drop(i);
    world_fs_write_ok = world_folder_writable();
    mb->path[0] = 'H'; mb->path[1] = ':'; mb->path[2] = '\\';
    for (n = 3, i = cut + 1; atos_path[i] && n < sizeof mb->path - 1; ++i)
        mb->path[n++] = (char)((atos_path[i] >= 'a' && atos_path[i] <= 'z') ? atos_path[i] - 32 : atos_path[i]);
    mb->path[n] = 0;
    {   /* nazwa programu bez rozszerzenia: tytul okna i podpis w docku */
        uint32_t k = 0, q;
        for (q = 3; mb->path[q] && mb->path[q] != '.' && k < sizeof world_title - 1; ++q)
            world_title[k++] = mb->path[q];
        world_title[k] = 0;
        if (!k) { world_title[0] = 'T'; world_title[1] = 'O'; world_title[2] = 'S'; world_title[3] = 0; }
    }
    mb->tail[0] = 0; mb->tail[1] = 0;
    mb->pad[1] = 0;
    world_kill_pending = 0;
    world_req_at = kernel_timer_ticks;
    ++mb->seq;
    ++g_world_runs;
    if (mb->agent != WORLD_RUN_MAGIC)
        return ATOS_TOS_RUN_QUEUED;		/* the desktop says "TOS IS STARTING" */
    if (world_surface) {			/* bring the TOS window forward */
        extern int kernel_wm_activate_pid(uint32_t pid);
        extern void kernel_gui_focus_set(uint32_t);
        (void)kernel_wm_activate_pid(WORLD_WM_PID);
        kernel_gui_focus_set(WORLD_WM_PID);
    }
    return 0;
}

/* Test hook: \SYSTEM\WORLD.RUN holds an ATOS path that is "double-clicked"
   once the agent listens (automated tests cannot click). */
void world_test_autorun(void)
{
    static int done;
    static uint32_t close_at;			/* 2nd line "CLOSE n": the user closes the window */
    static uint32_t min_at;			/* 2nd line "MIN n": the user minimises it */
    uint32_t size = 0, n = 0, i; uint8_t attr = 0;
    char buf[96];
    if (close_at && (int32_t)(kernel_timer_ticks - close_at) >= 0) {
        close_at = 0;
        if (world_surface)
            kernel_wm_close_window(WORLD_WM_PID, WORLD_WM_HANDLE);
    }
    if (min_at && (int32_t)(kernel_timer_ticks - min_at) >= 0) {
        extern uint32_t kdbg_test_minimize;
        min_at = 0;
        if (world_surface) kdbg_test_minimize = 1;	/* WM zwija wierzchnie okno */
    }
    if (done || !g_world_enabled || WORLD_MAILBOX_T->agent != WORLD_RUN_MAGIC)
        return;
    done = 1;
    if (kfat_stat_path("\\SYSTEM\\WORLD.RUN", &size, &attr) != FAT_FILE_FOUND || size == 0 || size >= sizeof buf)
        return;
    if (kfat_read_path_at("\\SYSTEM\\WORLD.RUN", 0, buf, sizeof buf - 1, &n) != FAT_FILE_FOUND)
        return;
    buf[n] = 0;
    for (i = 0; i < n && (unsigned char)buf[i] >= ' '; ++i) ;
    if (i < n) {				/* optional second line */
        uint32_t k = i, v = 0;
        buf[i] = 0;
        while (k < n && (unsigned char)buf[k] < ' ') ++k;
        if (k + 6 < n && buf[k] == 'C' && buf[k + 1] == 'L' && buf[k + 4] == 'E') {
            for (k += 6; k < n && buf[k] >= '0' && buf[k] <= '9'; ++k) v = v * 10u + (uint32_t)(buf[k] - '0');
            if (v) close_at = kernel_timer_ticks + v;
        } else if (k + 4 < n && buf[k] == 'M' && buf[k + 1] == 'I' && buf[k + 2] == 'N') {
            for (k += 4; k < n && buf[k] >= '0' && buf[k] <= '9'; ++k) v = v * 10u + (uint32_t)(buf[k] - '0');
            if (v) min_at = kernel_timer_ticks + v;	/* test: zwin okno do docka */
        }
    }
    (void)world_request_run(buf);
}
