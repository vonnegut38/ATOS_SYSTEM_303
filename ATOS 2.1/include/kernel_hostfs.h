/* kernel_hostfs.h - drive Z: served by the host (NF_ATOS_HOSTFS in the ATOS
   Hatari).  The kfat_* entry points route a "Z:" path here, so every caller
   (applications, the TOS persona, the desktop) sees one more drive.  The
   interface is the file-level one a TCP/IP (NetUSBee) backend will serve on
   real hardware. */
#ifndef KERNEL_HOSTFS_H
#define KERNEL_HOSTFS_H
#include <stdint.h>
#include "kernel_fat.h"
#ifndef __m68k__
/* host unit tests of kernel_fat.c: no drive Z: */
#define khost_is(p) 0
#define khost_stat(a,b,c) FAT_FILE_NOT_FOUND
#define khost_read(a,b,c,d,e) FAT_FILE_NOT_FOUND
#define khost_load(a,b,c,d) FAT_FILE_NOT_FOUND
#define khost_list(a,b,c) FAT_FILE_NOT_FOUND
#define khost_write_at(a,b,c,d,e) FAT_FILE_NOT_FOUND
#define khost_save(a,b,c) (-FAT_WRITE_INVALID)
#define khost_create(a) (-FAT_WRITE_INVALID)
#define khost_mkdir(a) (-FAT_WRITE_INVALID)
#define khost_delete(a) (-FAT_WRITE_INVALID)
#define khost_move(a,b) (-FAT_WRITE_INVALID)
#define khost_trash(a) (-FAT_WRITE_INVALID)
#define khost_copy(a,b) (-FAT_WRITE_INVALID)
#else
int khost_present(void);
static inline int khost_is(const char *p)
{ return p && (p[0] == 'Z' || p[0] == 'z' || p[0] == 'N' || p[0] == 'n') && p[1] == ':'; }
int knetfs_present(void);                      /* drive N: (SMB.SYS) */
enum fat_file_state khost_stat(const char *path, uint32_t *size, uint8_t *attr);
enum fat_file_state khost_read(const char *path, uint32_t offset, void *dst, uint32_t cap, uint32_t *got);
enum fat_file_state khost_load(const char *path, void *dst, uint32_t cap, uint32_t *size);
enum fat_file_state khost_list(const char *path, kfat_list_callback_t cb, void *ctx);
enum fat_file_state khost_write_at(const char *path, uint32_t offset, const void *src, uint32_t count, uint32_t *size);
int khost_save(const char *path, const void *src, uint32_t size);
int khost_create(const char *path);
int khost_mkdir(const char *path);
int khost_delete(const char *path);
int khost_move(const char *src, const char *dst);
int khost_trash(const char *path);
int khost_copy(const char *src, const char *dst);   /* either side may be Z: */
#endif
#endif
