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


/* Fixed addresses of the contract. */
#define WORLD_TABLE_ADDR   0x03F00000u
#define WORLD_IMAGE_ADDR   0x03000000u
#define WORLD_IMAGE_MAX    (4u * 1024u * 1024u)
/* Link base of the world's TT part (`.text` in the MACHINE_ATOS_THREAD link).
   The image is a PRG-style blob: 8-byte header (BRA, version, entry) followed
   by the payload that belongs exactly here. */
#define WORLD_TEXT_ADDR    0x03000800u

/* Screen buffer the world draws into.  In the final design this is a WM
   surface; here it is a static buffer so the loader can be tested alone. */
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
    t->st_base = (uint32_t)(uintptr_t)world_screen;
    t->st_size = sizeof world_screen;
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
int world_load(const char *name)
{
    static const char default_name[] = "\\SYSTEM\\WORLD.IMG";
    const char *path = name ? name : default_name;
    world_host_t *t = (world_host_t *)(uintptr_t)WORLD_TABLE_ADDR;
    uint32_t size = 0;
    enum fat_file_state st;

    g_world_entry = 0;
    g_world_image_size = 0;
    g_world_load_stage = 0;
    world_table_build();

    /* The kernel already speaks FAT (kfat_load_path); the loader only has to
       name a destination.  The image is copied verbatim - interpreting it is
       the world's business. */
    st = kfat_load_path(path, (void *)(uintptr_t)WORLD_IMAGE_ADDR,
                        WORLD_IMAGE_MAX, &size);
    if (st != FAT_FILE_FOUND || size < 8u) {
        g_world_load_stage = 2;		/* table ready, image missing */
        return -1;
    }

    /*
     * The image is a PRG-style blob: 8-byte header (BRA, version, entry, base)
     * followed by the payload, which belongs at `base` - for the thread build
     * that is 0x03000800 in TT-RAM (see docs/TOSBOX-MAPA-PAMIECI-20261027.md).
     * The file is staged at WORLD_IMAGE_ADDR and then moved to its base, so the
     * header itself never lands in the linked code.
     */
    {
        const uint8_t *hdr = (const uint8_t *)(uintptr_t)WORLD_IMAGE_ADDR;
        uint32_t entry = ((uint32_t)hdr[4] << 24) | ((uint32_t)hdr[5] << 16) |
                         ((uint32_t)hdr[6] << 8) | (uint32_t)hdr[7];
        uint32_t base = WORLD_TEXT_ADDR;
        uint32_t payload = size - 8u;

        g_world_image_size = payload;
        g_world_entry = entry;
        if (base == 0u || base + payload > WORLD_IMAGE_ADDR + WORLD_IMAGE_MAX)
            return -1;			/* not a thread image */
        t->tt_base = base;
        t->tt_size = payload;
        {
            uint8_t *dst = (uint8_t *)(uintptr_t)base;
            const uint8_t *src = hdr + 8;
            uint32_t n = payload;
            while (n--)
                *dst++ = *src++;
        }
        /* The low part of the world (sysvars below 0x800 are page 0, the rest
           is .low_stram BSS) is not in the file: zero the BSS window the linker
           guarantees to stay below 32 KB.  ATOS keeps nothing there - see the
           memory map document. */
        { extern void *memset(void *, int, unsigned long);
          memset((void *)(uintptr_t)0x800u, 0, 0x8000u - 0x800u); }
    }
    g_world_load_stage = 3;
    return 0;
}
