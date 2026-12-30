/* kernel_files.h - file access for kernel modules (SMBD.SYS), 30.12.2026.
 * Paths are full ATOS paths on the system volume: "C:\DIR\FILE.EXT"; long
 * names when list_long is there.  The kernel selects the boot volume before every call. */
#ifndef KERNEL_FILES_H
#define KERNEL_FILES_H
#include <stdint.h>
#define KERNEL_SERVICE_FILES 0x46494c45UL   /* "FILE" */
#define KERNEL_FILES_MAGIC   0x46494c31UL   /* "FIL1" */
#define KERNEL_FILES_VERSION 1u
/* errors: -1 not found, -2 invalid name, -3 exists, -4 disk full,
 *         -5 directory not empty, -6 volume read-only, -7 I/O or limit */
typedef int (*kfiles_list_cb)(const char *name, uint32_t size, uint32_t attributes,
                              uint32_t datetime, void *context);   /* return 0 to stop */
typedef int (*kfiles_list_long_cb)(const char *short_name, const char *long_name, uint32_t size,
                                   uint32_t attributes, uint32_t datetime, void *context);
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    int (*stat)(const char *path, uint32_t *size, uint8_t *attributes);
    int (*list)(const char *path, kfiles_list_cb cb, void *context);
    int32_t (*read)(const char *path, uint32_t offset, void *dst, uint32_t cap);   /* bytes */
    int (*save)(const char *path, const void *src, uint32_t size);                 /* create or replace */
    int (*create)(const char *path);                                               /* empty file */
    int (*mkdir)(const char *path);
    int (*remove)(const char *path);                                               /* file or empty dir */
    int (*move)(const char *from, const char *to);
    int (*space)(uint32_t *total_clusters, uint32_t *free_clusters, uint32_t *cluster_bytes);
    /* since 30.12.2026 (long file names): listing with both names; paths may
       then use long names in any component (check size before use) */
    int (*list_long)(const char *path, kfiles_list_long_cb cb, void *context);
} kernel_files_service_t;
#endif
