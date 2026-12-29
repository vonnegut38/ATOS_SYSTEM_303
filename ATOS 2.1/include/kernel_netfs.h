/* kernel_netfs.h - drive N: served by SMB.SYS (SMB2 client over NET.SYS),
 * 29.12.2026.  The request is the one drive Z: sends to the Hatari host
 * (system/kernel_hostfs.c): the same ops, the same 32-byte directory entries,
 * the same error codes, so every kfat_* caller sees one more drive.
 *   op 1 stat      -> out0 size, out1 attributes          -1 = not found
 *   op 2 list      a1 skip, a2 max, buf 32-byte entries   -> count, out0 total
 *   op 3 read      a1 offset, a2 count, buf               -> bytes
 *   op 4 save      buf, a2 size (create or replace)
 *   op 5 write_at  a1 offset, a2 count, buf (existing file) -> bytes
 *   op 6 mkdir   op 7 delete   op 8 move (path -> path2)   op 9 create (empty)
 *   op 10 trash    (no trash on a share: delete)
 * Errors: -1 not found / invalid, -3 exists, -4 not empty, other < 0 = I/O. */
#ifndef KERNEL_NETFS_H
#define KERNEL_NETFS_H
#include <stdint.h>
typedef struct {
    uint32_t op, a1, a2, buf, cap, out0, out1;
    char path[64], path2[64];          /* without the drive: "\DIR\FILE.EXT" */
} knetfs_req_t;                         /* = hfs_req_t in kernel_hostfs.c */
#define KERNEL_NETFS_MAGIC   0x4e465331UL   /* "NFS1" */
#define KERNEL_NETFS_VERSION 1u
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    int32_t (*call)(knetfs_req_t *req);
    int (*status)(char *text, uint32_t cap);   /* "N: \\SERVER\SHARE (connected)" */
    const uint32_t *stats;                      /* [0] requests [1] errors [2] connects [3] bytes read [4] bytes written */
    int (*reload)(void);                        /* re-read SMB.CFG, drop the connection; 0 = no share configured */
} kernel_netfs_service_t;
#endif
