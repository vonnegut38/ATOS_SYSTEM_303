/* diskcore.h - partition tables and FAT formatting for DISKS.APP (and the
 * host test).  30.12.2026.  Pure C, no kernel calls: all sector I/O goes
 * through dc_io, 512-byte sectors.
 *
 * Schemes
 *   AHDI (Atari): root sector 0, up to 4 primary partitions, "BGM"/"GEM",
 *     FAT16 with 512-byte sectors - the layout the ATOS release image uses
 *     and EmuTOS boots from (C: of the card).  At most 512 MB a partition.
 *   MBR (PC): up to 4 primary partitions, FAT32 (type 0x0C) or FAT16 (0x0E),
 *     first partition at 1 MB - for USB sticks and disks shared with a PC.
 *     ATOS reads both; TOS/EmuTOS only AHDI.
 */
#ifndef DISKCORE_H
#define DISKCORE_H
#include <stdint.h>

typedef int (*dc_io)(void *ctx, uint32_t lba, uint32_t count, void *buf, int write);   /* 1 ok */

#define DC_NONE 0u
#define DC_AHDI 1u
#define DC_MBR  2u
#define DC_FS_UNKNOWN 0u
#define DC_FS_EMPTY   1u
#define DC_FS_FAT12   2u
#define DC_FS_FAT16   3u
#define DC_FS_FAT32   4u
#define DC_AHDI_MAX_MB 512u
#define DC_MBR_ALIGN 2048u                 /* 1 MB */

typedef struct {
    uint8_t used, type, fs, flags;         /* type: MBR byte; AHDI: 0 */
    char id[4];                            /* AHDI "BGM"/"GEM", MBR "" */
    uint32_t start, size;                  /* sectors */
    char label[12];
} dc_part_t;
typedef struct {
    uint8_t scheme, count;
    uint32_t disk_sectors;                 /* from the table (AHDI hd_siz), 0 if unknown */
    dc_part_t p[4];
} dc_table_t;

int dc_read_table(dc_io io, void *ctx, dc_table_t *t);           /* 1 ok (scheme may be DC_NONE), 0 I/O */
int dc_write_table(dc_io io, void *ctx, const dc_table_t *t, uint32_t disk_sectors);
/* format a partition; fat32 = 1 for FAT32 (MBR only), atari = AHDI style.
   progress(done, total) may be 0.  Returns 1 ok, 0 I/O, -1 size not possible. */
int dc_format(dc_io io, void *ctx, uint32_t start, uint32_t size, int fat32, int atari,
              const char *label, uint32_t serial, void (*progress)(uint32_t, uint32_t));
/* first free sector after the partitions, aligned for the scheme */
uint32_t dc_next_start(const dc_table_t *t);
/* largest partition (sectors) that can be added at dc_next_start() */
uint32_t dc_max_new(const dc_table_t *t, uint32_t disk_sectors);
const char *dc_fs_name(uint8_t fs);
#endif
