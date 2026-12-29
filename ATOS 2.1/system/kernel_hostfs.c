/*
 * kernel_hostfs.c - ATOS drive Z: served by the host through NF_ATOS_HOSTFS
 * (src/debug/nf_atos_hostfs.inc.c in the ATOS Hatari).  Emulator only: on a
 * real machine the probe fails and Z: does not exist.  Paths arrive as
 * "Z:\DIR\FILE.EXT"; the host maps them to its folder (8.3 aliases).
 */
#include "kernel_hostfs.h"
#include "kernel_memory.h"

extern int ksnd_nf_probe(const char *name, uint32_t *id_out);
extern int32_t knetfs_call(void *req);        /* kernel_module.c: SMB.SYS, drive N: */

typedef struct {
    uint32_t op, a1, a2, buf, cap, out0, out1;
    char path[64], path2[64];
} hfs_req_t;                                  /* 156 bytes, layout = host side */
static hfs_req_t req;
static uint32_t hfs_id;
static uint8_t hfs_probed;
static uint8_t page[32u * 32u];
uint32_t kdbg_hostfs_calls, kdbg_hostfs_errors;

int khost_present(void)
{
    if (!hfs_probed) { hfs_probed = 1; if (ksnd_nf_probe("NF_ATOS_HOSTFS", &hfs_id) != 1) hfs_id = 0; }
    return hfs_id != 0;
}
static int32_t nf(uint32_t id, const void *arg)
{
    register uint32_t d0 __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tclr.l -(%%sp)\n\t"
                         ".word 0x7301\n\tlea 12(%%sp),%%sp"
                         : "=d"(d0) : "r"(arg), "r"(id) : "memory", "cc");
    return (int32_t)d0;
}
static void put_path(char *d, const char *s)
{
    unsigned i = 0;
    if (s && s[1] == ':') s += 2;
    for (; s && s[i] && i < 63u; ++i) d[i] = s[i];
    d[i] = 0;
}
static int32_t call(uint32_t op, const char *path, const char *path2, uint32_t a1, uint32_t a2, const void *buf, uint32_t cap)
{
    int32_t r;
    int netd = path && (path[0] == 'N' || path[0] == 'n');
    if (!netd && !khost_present()) return -1;
    req.op = op; req.a1 = a1; req.a2 = a2; req.buf = (uint32_t)(uintptr_t)buf; req.cap = cap;
    req.out0 = req.out1 = 0;
    put_path(req.path, path); put_path(req.path2, path2);
    ++kdbg_hostfs_calls;
    r = netd ? knetfs_call(&req) : nf(hfs_id, &req);
    if (r < 0) ++kdbg_hostfs_errors;
    return r;
}
static char upc_drive(const char *p) { return (char)(p[0] & 0xdf); }
static int werr(int32_t r)
{
    if (r >= 0) return 0;
    switch (r) {
    case -1: return -FAT_WRITE_INVALID;
    case -3: return -FAT_WRITE_EXISTS;
    case -4: return -FAT_WRITE_NOT_EMPTY;
    }
    return -FAT_WRITE_IO;
}
enum fat_file_state khost_stat(const char *path, uint32_t *size, uint8_t *attr)
{
    int32_t r = call(1, path, 0, 0, 0, 0, 0);
    if (r == -1) return FAT_FILE_NOT_FOUND;
    if (r < 0) return FAT_FILE_IO_FAILED;
    if (size) *size = req.out0;
    if (attr) *attr = (uint8_t)req.out1;
    return FAT_FILE_FOUND;
}
enum fat_file_state khost_read(const char *path, uint32_t offset, void *dst, uint32_t cap, uint32_t *got)
{
    int32_t r = call(3, path, 0, offset, cap, dst, cap);
    if (r == -1) return FAT_FILE_NOT_FOUND;
    if (r < 0) return FAT_FILE_IO_FAILED;
    if (got) *got = (uint32_t)r;
    return FAT_FILE_FOUND;
}
enum fat_file_state khost_load(const char *path, void *dst, uint32_t cap, uint32_t *size)
{
    uint32_t sz = 0, got = 0; uint8_t a = 0; enum fat_file_state s = khost_stat(path, &sz, &a);
    if (s != FAT_FILE_FOUND) return s;
    if ((a & 0x10u) || sz > cap) return FAT_FILE_CORRUPT;
    s = khost_read(path, 0, dst, sz, &got);
    if (s != FAT_FILE_FOUND) return s;
    if (got != sz) return FAT_FILE_IO_FAILED;
    if (size) *size = sz;
    return FAT_FILE_FOUND;
}
enum fat_file_state khost_list(const char *path, kfat_list_callback_t cb, void *ctx)
{
    uint32_t skip = 0;
    if (!cb) return FAT_FILE_CORRUPT;
    for (;;) {
        int32_t r = call(2, path, 0, skip, 32u, page, sizeof page), k;
        if (r == -1) return FAT_FILE_NOT_FOUND;
        if (r < 0) return FAT_FILE_IO_FAILED;
        for (k = 0; k < r; ++k) {
            const uint8_t *e = page + k * 32; char name[13]; unsigned i;
            uint32_t size = ((uint32_t)e[16] << 24) | ((uint32_t)e[17] << 16) | ((uint32_t)e[18] << 8) | e[19];
            uint32_t dt = ((uint32_t)e[20] << 24) | ((uint32_t)e[21] << 16) | ((uint32_t)e[22] << 8) | e[23];
            for (i = 0; i < 12u && e[i]; ++i) name[i] = (char)e[i];
            name[i] = 0;
            if (!cb(name, size, e[13], dt, ctx)) return FAT_FILE_FOUND;
        }
        skip += (uint32_t)r;
        if (r < 32 || skip >= req.out0) return FAT_FILE_FOUND;
    }
}
enum fat_file_state khost_write_at(const char *path, uint32_t offset, const void *src, uint32_t count, uint32_t *size)
{
    int32_t r = call(5, path, 0, offset, count, src, count);
    if (r < 0) return r == -1 ? FAT_FILE_NOT_FOUND : FAT_FILE_IO_FAILED;
    if (size) *size = (uint32_t)r;
    return FAT_FILE_FOUND;
}
int khost_save(const char *path, const void *src, uint32_t size) { return werr(call(4, path, 0, 0, size, src, size)); }
int khost_create(const char *path)
{
    uint32_t s; uint8_t a;
    if (khost_stat(path, &s, &a) == FAT_FILE_FOUND) return -FAT_WRITE_EXISTS;
    return werr(call(9, path, 0, 0, 0, 0, 0));
}
int khost_mkdir(const char *path) { return werr(call(6, path, 0, 0, 0, 0, 0)); }
int khost_delete(const char *path) { return werr(call(7, path, 0, 0, 0, 0, 0)); }
int khost_trash(const char *path) { return werr(call(10, path, 0, 0, 0, 0, 0)); }
int khost_copy(const char *src, const char *dst)
{
    uint32_t size = 0, got = 0; uint8_t attr = 0; void *buf; int r;
    enum fat_file_state s = khost_is(src) ? khost_stat(src, &size, &attr) : kfat_stat_path(src, &size, &attr);
    if (s != FAT_FILE_FOUND || (attr & 0x10u)) return -FAT_WRITE_INVALID;
    if (khost_is(dst)) { uint32_t s2; uint8_t a2; if (khost_stat(dst, &s2, &a2) == FAT_FILE_FOUND) return -FAT_WRITE_EXISTS; }
    else { uint32_t s2; uint8_t a2; if (kfat_stat_path(dst, &s2, &a2) == FAT_FILE_FOUND) return -FAT_WRITE_EXISTS; }
    buf = kmem_alloc(size ? size : 1u, 16u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1);
    if (!buf) return -FAT_WRITE_LIMIT;
    s = khost_is(src) ? khost_load(src, buf, size, &got) : kfat_load_path(src, buf, size, &got);
    if (s != FAT_FILE_FOUND || got != size) r = -FAT_WRITE_IO;
    else r = khost_is(dst) ? khost_save(dst, buf, size) : kfat_save_path(dst, buf, size);
    kmem_free(buf, KMEM_OWNER_KERNEL);
    return r;
}
int khost_move(const char *src, const char *dst)
{
    int r;
    if (khost_is(src) && khost_is(dst) && upc_drive(src) == upc_drive(dst)) return werr(call(8, src, dst, 0, 0, 0, 0));
    r = khost_copy(src, dst);                 /* across drives: copy, then remove */
    if (r) return r;
    return khost_is(src) ? khost_delete(src) : kfat_delete_path(src);
}
