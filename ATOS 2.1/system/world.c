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
static uint8_t world_screen[640u * 400u / 8u] __attribute__((aligned(256)));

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
} world_host_t;

/* Diagnostics readable from a test (and from the BIOS symbol table). */
volatile uint32_t g_world_load_stage;    /* 0 = idle, 1 = table, 2 = image, 3 = ready */
volatile uint32_t g_world_entry;
volatile uint32_t g_world_image_size;
volatile uint32_t g_world_ticks_in;      /* ticks the kernel delivered */
volatile uint32_t g_world_load_reason;   /* 0 = ok; see docs for the codes */
volatile uint32_t g_world_st_largest;    /* largest free ST block when asked */
/* TT-RAM available to the world, set by the kernel before world_load(). */
volatile uint32_t g_world_tt_bytes;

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
    t->screen = world_screen;
    t->st_base = (uint32_t)(uintptr_t)(world_st_pool ? world_st_pool : world_screen);
    t->st_size = world_st_pool ? WORLD_ST_POOL_SIZE : sizeof world_screen;
    t->tt_base = WORLD_IMAGE_ADDR;
    t->tt_size = 0;                       /* filled in once the size is known */
    t->flush = world_flush;
    t->set_color = world_set_color;
    t->ikbd_read = world_ikbd_read;
    t->read_sectors = world_read_sectors;
    t->write_sectors = world_write_sectors;
    t->disk_sectors = 0;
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
/* ATOS page 0, saved while the world owns it (2 KB: vectors + TOS sysvars). */
static uint8_t atos_page0[0x800] __attribute__((aligned(4)));

extern void world_jump(void *entry, void *stack);

/*
 * world_enter - hand the machine over to the world.
 *
 * Page 0 is copied aside first: the world installs its own vectors and sysvars
 * there and there is no way back yet.  The stack is the top of the world's TT
 * image, which the link guarantees to be inside its own block.
 */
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
        /* 0x3F00 sits in the world's reserved low area, below its .low_stram
           and above the BIOS's variables: a safe place for a trap stub. */
        *((volatile uint16_t *)(uintptr_t)0x3F00u) = 0x60FEu;	/* bra.s * */
        for (i = 0; i < 0x100u; ++i)
            vec[i] = 0x3F00u;
    }

    world_jump((void *)(uintptr_t)g_world_entry,
               (void *)(uintptr_t)(WORLD_TEXT_ADDR + g_world_image_size - 16u));
    return 0;				/* not reached */
}

int world_load(const char *name)
{
    static const char default_name[] = "\\SYSTEM\\WORLD.IMG";
    const char *path = name ? name : default_name;
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;
    uint32_t size = 0;
    enum fat_file_state st;
    const uint8_t *hdr;
    uint32_t entry, base, end;

    g_world_entry = 0;
    g_world_image_size = 0;
    g_world_load_stage = 0;
    g_world_load_reason = 0;
    if (g_world_tt_bytes < 4u * 1024u * 1024u) {
        g_world_load_reason = 8;		/* no TT-RAM: refuse to start */
        g_world_load_stage = 1;
        return -1;
    }
    world_table_build();

    /* 2 MB of ST-RAM for the world's programs (screen, DMA buffers,
       Mxalloc(...,0)).  Without it the world would only get its screen, which
       is not enough to run anything - refuse instead of pretending. */
    g_world_st_largest = kmem_user_largest(0);
    if (world_st_pool == 0)
        world_st_pool = kmem_alloc(WORLD_ST_POOL_SIZE, 256u, KMEM_OWNER_KERNEL, 0u, 0);
    if (world_st_pool == 0) {
        g_world_load_reason = 7;		/* no ST-RAM pool for the world */
        return -1;
    }
    world_table_build();			/* publish base/size of the pool */

    st = kfat_load_path(path, (void *)(uintptr_t)WORLD_IMAGE_ADDR,
                        WORLD_IMAGE_MAX, &size);
    if (st != FAT_FILE_FOUND) {
        g_world_load_reason = 1;		/* image missing / unreadable */
        g_world_load_stage = 2;
        return -1;
    }
    g_world_load_stage = 2;

    /*
     * The image decides where it goes: an Atari OS header is
     *     +0  BRA.S   to the code       +4  reseth  = entry point
     *     +8  os_beg  = load address    +12 os_end  = end of the image
     *     +28 code and data
     * (bios/startup.S, _os_header).  Taking the addresses FROM THE HEADER and
     * checking them against the window reserved for the world is what keeps a
     * broken or hostile image from writing anywhere in the kernel: nothing is
     * copied until every check below passes, and no check can be skipped.
     */
    if (size < 32u) {
        g_world_load_reason = 2;		/* too small to hold a header */
        return -1;
    }
    hdr = (const uint8_t *)(uintptr_t)WORLD_IMAGE_ADDR;
    entry = ((uint32_t)hdr[4] << 24) | ((uint32_t)hdr[5] << 16) |
            ((uint32_t)hdr[6] << 8) | (uint32_t)hdr[7];
    base  = ((uint32_t)hdr[8] << 24) | ((uint32_t)hdr[9] << 16) |
            ((uint32_t)hdr[10] << 8) | (uint32_t)hdr[11];
    end   = ((uint32_t)hdr[12] << 24) | ((uint32_t)hdr[13] << 16) |
            ((uint32_t)hdr[14] << 8) | (uint32_t)hdr[15];

    /* The world may only be linked inside its own TT window. */
    if (base < WORLD_WINDOW_MIN || base >= WORLD_WINDOW_MAX || (base & 3u)) {
        g_world_load_reason = 3;		/* load address outside the window */
        return -1;
    }
    if (base + size > WORLD_WINDOW_MAX) {
        g_world_load_reason = 4;		/* image would run past the window */
        return -1;
    }
    /* os_end points at the end of the OS *including* its low-RAM BSS, so it is
       not obliged to sit inside the file: only sanity-check it, never reject on
       it.  (In the split build __endvdibss lives in low RAM and would always
       look "outside" the image.) */
    if (end != 0u && end < base)
        g_world_load_reason = 5;		/* must at least be above the image */
    if (g_world_load_reason != 0u) {
        return -1;				/* os_end below the image base */
    }
    if (entry < base || entry >= base + size || (entry & 1u)) {
        g_world_load_reason = 6;		/* entry not inside the image */
        return -1;
    }

    /* All checks passed: move the image to where its header says it belongs.
       Copy forwards; the staging area is below the link address, so the ranges
       cannot overlap in a way that matters. */
    {
        uint8_t *dst = (uint8_t *)(uintptr_t)base;
        const uint8_t *src = hdr;
        uint32_t n = size;
        while (n--)
            *dst++ = *src++;
    }

    g_world_entry = entry;
    g_world_image_size = size;
    t->tt_base = base;
    t->tt_size = size;

    /*
     * Clear the world's low-BSS window.  0x0-0x7FF is page 0 (swapped per
     * context, not cleared here), 0x800-0x3E60 is the BIOS's own variables
     * (see the memory map document) and the world's .low_stram lives from
     * 0x4000.  Zeroing 0x800-0x4000 would wipe ATOS state that is still in
     * use, which is exactly the kind of "it worked in the test" bug this
     * check exists to prevent.
     */
    { extern void *memset(void *, int, unsigned long);
      memset((void *)(uintptr_t)WORLD_LOW_BSS_START, 0,
             WORLD_LOW_BSS_END - WORLD_LOW_BSS_START); }

    g_world_load_stage = 3;
    return 0;
}
