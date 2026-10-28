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


/* Fixed addresses of the contract. */
#define WORLD_TABLE_ADDR   0x03F00000u
#define WORLD_IMAGE_ADDR   0x03000000u
#define WORLD_IMAGE_MAX    (4u * 1024u * 1024u)
/* Link base of the world's TT part (`.text` in the MACHINE_ATOS_THREAD link).
   The image is a PRG-style blob: 8-byte header (BRA, version, entry) followed
   by the payload that belongs exactly here. */
#define WORLD_TEXT_ADDR    0x03000800u
/* Window reserved for the world in TT-RAM (see the memory map document). */
#define WORLD_LOW_BSS_START 0x4000u	/* world's .low_stram (linker places it here) */
#define WORLD_LOW_BSS_END   0x8000u	/* linker ASSERT keeps it below 32 KB */
#define WORLD_TT_REQUIRED  (WORLD_TABLE_ADDR + 0x800u - 0x01000000u)	/* ~47.5 MB */
#define WORLD_WINDOW_MIN   0x03000000u
#define WORLD_WINDOW_MAX   0x03F00000u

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

/* ATOS page 0, saved while the world owns it (2 KB: vectors + TOS sysvars). */
static uint8_t atos_page0[0x800] __attribute__((aligned(4)));

static void world_flush(void) { }
static void world_set_color(uint32_t index, uint32_t rgb) { (void)index; (void)rgb; }
static int32_t world_ikbd_read(uint8_t *buffer, uint32_t max) { (void)buffer; (void)max; return 0; }
static int32_t world_read_sectors(uint32_t lba, uint32_t count, uint8_t *buffer)
{ (void)lba; (void)count; (void)buffer; return -11; }   /* EREADF until wired */
static int32_t world_write_sectors(uint32_t lba, uint32_t count, uint8_t *buffer)
{ (void)lba; (void)count; (void)buffer; return -13; }   /* EWRPRO */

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
    t->disk_sectors = 0;
    t->consume_ticks = 0;		/* published by the world, never by us */
    t->host_vectors = (uint32_t *)(uintptr_t)atos_page0;	/* filled by world_enter() */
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
    if (g_world_in_slice && t->consume_ticks != 0)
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
    static const char default_name[] = "\\SYSTEM\\WORLD.IMG";
    const char *path = name ? name : default_name;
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
    if (g_world_tt_bytes < WORLD_TT_REQUIRED) {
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

static void page0_copy(uint8_t *dst, const uint8_t *src)
{
    uint32_t *d = (uint32_t *)(void *)(dst + 8), *e = (uint32_t *)(void *)(dst + 0x800);
    const uint32_t *q = (const uint32_t *)(const void *)(src + 8);
    while (d < e)
        *d++ = *q++;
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
    for (i = 64u; i < 256u; ++i)
        wv[i] = kv[i];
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
    return 0;
}

/* One slice: the world runs until the next kernel Timer C tick. */
void world_service(void)
{
    if (!g_world_enabled)
        return;
    ++g_world_slices;
    world_run_slice();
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
static uint8_t *world_surface;
static uint32_t world_present_at;
static uint8_t world_shadow[32000];

void world_present(void)
{
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;
    const uint8_t *src;
    uint8_t *saved_override;
    uint16_t saved_pitch;
    uint32_t i, changed = 0;

    if (!g_world_enabled || !world_started || t->screen == 0)
        return;
    if ((uint32_t)(kernel_timer_ticks - world_present_at) < WORLD_PRESENT_TICKS)
        return;
    world_present_at = kernel_timer_ticks;
    if (world_surface == 0) {
        uint16_t sw = kvideo_mode_width();
        int16_t x = (int16_t)(sw > 640u ? (sw - 640u) / 2u : 0u);
        kernel_wm_set_window(WORLD_WM_PID, WORLD_WM_HANDLE, x, 40, 640, 400 + 16);
        kernel_wm_set_title(WORLD_WM_PID, WORLD_WM_HANDLE, "TOS");
        world_surface = kernel_wm_app_surface(WORLD_WM_PID, WORLD_WM_HANDLE);
        if (world_surface == 0)
            return;
        (void)kgfx_set_palette(WORLD_PAL_PAPER, 0xFFFu);
        (void)kgfx_set_palette(WORLD_PAL_INK, 0x000u);
        changed = 1;
    }
    src = t->screen;
    for (i = 0; i < sizeof world_shadow; ++i)
        if (world_shadow[i] != src[i]) { changed = 1; break; }
    if (!changed)
        return;
    for (; i < sizeof world_shadow; ++i)
        world_shadow[i] = src[i];
    saved_override = kgfx_planar_surface_override;
    saved_pitch = kgfx_planar_surface_pitch;
    kgfx_planar_surface_override = world_surface;
    kgfx_planar_surface_pitch = kvideo_mode_width();
    kgfx_blit_mono(world_shadow, 0, 0, 640, 400, 80, WORLD_PAL_INK, WORLD_PAL_PAPER);
    kgfx_planar_surface_override = saved_override;
    kgfx_planar_surface_pitch = saved_pitch;
    kernel_wm_app_dirty(world_surface, 0, 0, 640, 400);
    ++g_world_presents;
}
