/* atos_disk.h - ATOS_CALL_DISK (99): raw disk access for DISKS.APP.
 * 30.12.2026.
 *
 *   d1=0 list:    a0=atos_disk_info_t[d2]          -> device count
 *   d1=1 read:    d2=dev | count<<16 (1..8), a0=buffer (count*512), a1=lba -> 0
 *   d1=2 write:   as read.  Refused (-13) for the boot device and for a
 *                 device whose volumes are still attached (detach first).
 *   d1=3 detach:  d2=dev: its volumes go offline (letters are kept)  -> 0
 *   d1=4 rescan:  d2=dev: read its partition table again; new volumes take
 *                 the device's old letters first                  -> volumes
 *
 * Device ids: 0..7 ACSI, 0x80/0x81 IDE master/slave, 0xC0 USB stick.
 * The floppy has its own call (ATOS_CALL_FLOPPY_FORMAT, 91).
 */
#ifndef ATOS_DISK_H
#define ATOS_DISK_H
#include <stdint.h>

#define ATOS_DISK_MAX 12u
#define ATOS_DISK_BOOT     1u   /* holds the boot volume: never written */
#define ATOS_DISK_MOUNTED  2u   /* has attached volumes */
#define ATOS_DISK_REMOVABLE 4u  /* USB */
#define ATOS_DISK_SIZE_EST 8u   /* capacity found by probing, not reported */

typedef struct {
    uint8_t dev, flags, volumes, first_letter;   /* first_letter: 'C'.. or 0 */
    uint32_t sectors;                           /* 512-byte sectors, 0 unknown */
    char name[24];
} atos_disk_info_t;                             /* 32 bytes */

_Static_assert(sizeof(atos_disk_info_t) == 32u, "disk info ABI size");
#endif
