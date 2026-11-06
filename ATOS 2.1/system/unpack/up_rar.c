/* up_rar.c - RAR archives through dmc_unrar (RAR 1.5 - 5). */
#include "up.h"
#include "dmc_cfg.h"
#define DMC_UNRAR_HEADER_FILE_ONLY
#include "dmc_unrar.c"

static void *ra_alloc(void *o, dmc_unrar_size_t items, dmc_unrar_size_t size)
{ (void)o; return up_alloc((uint32_t)(items * size)); }
void *up_realloc(void *p, uint32_t n);
static void *ra_realloc(void *o, void *p, dmc_unrar_size_t items, dmc_unrar_size_t size)
{ (void)o; return up_realloc(p, (uint32_t)(items * size)); }
static void ra_free(void *o, void *p) { (void)o; up_free(p); }
static bool ra_cancel(void *o) { (void)o; up_poll(); return true; }

static char rpath[300], rname[520];
int up_rar(const uint8_t *d, uint32_t n, up_sink_t *s)
{
    dmc_unrar_archive a; dmc_unrar_size_t i, count;
    if (dmc_unrar_archive_init(&a) != DMC_UNRAR_OK) return UP_E_FORMAT;
    a.alloc.func_alloc = ra_alloc; a.alloc.func_realloc = ra_realloc; a.alloc.func_free = ra_free;
    a.cancel.func = ra_cancel;
    if (dmc_unrar_archive_open_mem(&a, d, n) != DMC_UNRAR_OK) { dmc_unrar_archive_close(&a); return UP_E_FORMAT; }
    count = dmc_unrar_get_file_count(&a);
    for (i = 0; i < count; ++i) {
        const dmc_unrar_file *st = dmc_unrar_get_file_stat(&a, i);
        uint32_t size;
        if (!st) continue;
        rname[0] = 0;
        dmc_unrar_get_filename(&a, i, rname, sizeof rname);
        up_cleanpath(rpath, sizeof rpath, rname, up_strlen(rname));
        if (!rpath[0]) continue;
        if (dmc_unrar_file_is_directory(&a, i)) { if (s->dir(s, rpath) < 0) break; continue; }
        if (st->uncompressed_size > 0x7fffffffu) { s->skip(s, rpath, UP_WHY_MEM); continue; }
        size = (uint32_t)st->uncompressed_size;
        if (dmc_unrar_file_is_supported(&a, i) != DMC_UNRAR_OK) { s->skip(s, rpath, UP_WHY_METHOD); continue; }
        if (s->listing) { if (s->file(s, rpath, 0, size) < 0) break; continue; }
        {
            uint8_t *out = (uint8_t *)up_alloc(size + 1u); dmc_unrar_size_t got = 0; dmc_unrar_return r; int rr;
            if (s->begin) s->begin(s, rpath, size); 
            if (!out) { s->skip(s, rpath, UP_WHY_MEM); continue; }
            r = dmc_unrar_extract_file_to_mem(&a, i, out, size, &got, true);
            if (r != DMC_UNRAR_OK || got != size) {
                up_free(out);
                s->skip(s, rpath, r == DMC_UNRAR_FILE_CRC32_FAIL ? UP_WHY_CRC :
                                  r == DMC_UNRAR_ALLOC_FAIL ? UP_WHY_MEM : UP_WHY_CORRUPT);
                continue;
            }
            rr = s->file(s, rpath, out, size);
            up_free(out);
            if (rr < 0) break;
        }
    }
    dmc_unrar_archive_close(&a);
    return 0;
}
