/*
 * atos_selfdisk.c - a synthetic AHDI+FAT12 disk, for the standalone world test
 *
 * The real world gets its sectors from ATOS (atos_host.read_sectors).  The
 * standalone test has no ATOS, so this file synthesizes a tiny, valid disk on
 * the fly instead of embedding a 720 KB blob in the image:
 *
 *   sector 0        AHDI root sector, one "BGM" partition at sector 2
 *   sector 2..1441  a 720 KB FAT12 volume (empty root, no AUTO folder)
 *
 * It exists so EmuTOS can run its own partition scan, BPB handling and FAT code
 * against the ATOS disk layer - if the desktop comes up, that layer works.
 *
 * Copyright (C) 2026 The ATOS project.  GPL-2.0-or-later, like EmuTOS.
 */

#include "emutos.h"
#include "atos.h"
#include "gemerror.h"

#ifdef ATOS_SELFTEST

#define SEC_SIZE	512u
#define PART_START	2u
#define PART_SECTORS	1440u			/* 720 KB */
#define IMAGE_SECTORS	(PART_START + PART_SECTORS)

/* FAT12 geometry of the partition: 512 B sectors, 2 per cluster, 2 FATs,
   112 root entries, 3 sectors per FAT (707 clusters). */
#define VOL_RESERVED	1u
#define VOL_FATS	2u
#define VOL_ROOT_SECTORS 7u
#define VOL_SPF		3u
#define VOL_TOTAL	1440u

static void put16(UBYTE *p, UWORD v) { p[0] = (UBYTE)(v >> 8); p[1] = (UBYTE)v; }
static void put32(UBYTE *p, ULONG v) { p[0] = (UBYTE)(v >> 24); p[1] = (UBYTE)(v >> 16); p[2] = (UBYTE)(v >> 8); p[3] = (UBYTE)v; }

static void build_root_sector(UBYTE *s)
{
    ULONG sum = 0;
    int i;

    put32(s + 0x1c2, IMAGE_SECTORS);		/* hd_siz */
    s[0x1c6] = 1;				/* partition exists */
    s[0x1c7] = 'B'; s[0x1c8] = 'G'; s[0x1c9] = 'M';
    put32(s + 0x1ca, PART_START);
    put32(s + 0x1ce, PART_SECTORS);

    put16(s + 510, 0);				/* checksum: sum of 256 words == 0x1234 */
    for (i = 0; i < 256; ++i)
        sum += ((ULONG)s[i * 2] << 8) | s[i * 2 + 1];
    put16(s + 510, (UWORD)(0x1234u - sum));
}

static void build_boot_sector(UBYTE *s)
{
    s[0] = 0x60; s[1] = 0x1c;			/* BRA.S past the BPB, like a real boot sector */
    put16(s + 11, SEC_SIZE);			/* bytes per sector */
    s[13] = 2;					/* sectors per cluster */
    put16(s + 14, VOL_RESERVED);		/* reserved sectors */
    s[16] = VOL_FATS;
    put16(s + 17, 112);				/* root entries */
    put16(s + 19, VOL_TOTAL);			/* total sectors (16-bit) */
    s[21] = 0xf9;				/* media descriptor */
    put16(s + 22, VOL_SPF);			/* sectors per FAT */
    put16(s + 24, 9);				/* sectors per track */
    put16(s + 26, 2);				/* heads */
    put32(s + 28, PART_START);			/* hidden sectors */
    put32(s + 32, 0);				/* total sectors (32-bit) */
    put16(s + 36, 0);				/* drive number */
    s[38] = 0x29;				/* extended boot signature */
    put32(s + 39, 0x41544f53UL);		/* volume id: "ATOS" */
    for (int i = 0; i < 11; ++i) s[43 + i] = ' ';
    s[43] = 'W'; s[44] = 'O'; s[45] = 'R'; s[46] = 'L'; s[47] = 'D';
    s[54] = 'F'; s[55] = 'A'; s[56] = 'T'; s[57] = '1'; s[58] = '2';
    s[510] = 0x55; s[511] = 0xaa;
}

/* Build one sector of the synthetic disk. */
static void build_sector(ULONG lba, UBYTE *buf)
{
    ULONG i;

    for (i = 0; i < SEC_SIZE; ++i)
        buf[i] = 0;

    if (lba == 0) {
        build_root_sector(buf);
        return;
    }
    if (lba < PART_START || lba >= IMAGE_SECTORS)
        return;

    {
        ULONG p = lba - PART_START;
        if (p == 0) {
            build_boot_sector(buf);
        } else if (p >= VOL_RESERVED && p < VOL_RESERVED + VOL_FATS * VOL_SPF) {
            /* both FATs: only the first three bytes matter for an empty volume */
            if ((p - VOL_RESERVED) % VOL_SPF == 0) {
                buf[0] = 0xf9; buf[1] = 0xff; buf[2] = 0xff;
            }
        }
        /* root directory and data area stay zeroed: empty volume, no AUTO */
    }
}

WORD atos_selfdisk_read_sectors(ULONG lba, UWORD count, UBYTE *buffer)
{
    while (count--) {
        if (lba >= IMAGE_SECTORS)
            return EREADF;
        build_sector(lba++, buffer);
        buffer += SEC_SIZE;
    }
    return E_OK;
}

WORD atos_selfdisk_write_sectors(ULONG lba, UWORD count, UBYTE *buffer)
{
    (void)lba; (void)count; (void)buffer;
    return EWRPRO;				/* read-only test volume */
}

#endif /* ATOS_SELFTEST */
