/* up_msa.c - MSA floppy images (Magic Shadow Archiver): the tracks are
   expanded into a plain .ST image and the files of its FAT12 file system are
   extracted.  Also used for raw .ST images. */
#include "up.h"

static char path[300];
typedef struct {
    const uint8_t *img; uint32_t size;
    unsigned bps, spc, rsv, nfat, rootn, spf; uint32_t total, data0, clusters;
} fat_t;
static unsigned fat_next(const fat_t *f, unsigned c)
{
    uint32_t off = (uint32_t)f->rsv * f->bps + (c * 3u) / 2u;
    unsigned v;
    if (off + 1u >= f->size) return 0xfff;
    v = (unsigned)(f->img[off] | (f->img[off + 1] << 8));
    return (c & 1u) ? v >> 4 : v & 0xfffu;
}
static int walk(const fat_t *f, const uint8_t *dir, uint32_t entries, unsigned first, const char *prefix, up_sink_t *s, unsigned depth);
/* read a cluster chain into a fresh buffer (size bytes, or the whole chain if dir) */
static uint8_t *chain(const fat_t *f, unsigned c, uint32_t size, uint32_t *got, int isdir)
{
    uint32_t cl = (uint32_t)f->spc * f->bps, o = 0, cap = isdir ? 64u * cl : size, guard = 0;
    uint8_t *b = (uint8_t *)up_alloc(cap + 1u);
    if (!b) return 0;
    while (c >= 2u && c < 0xff0u && o < cap && guard++ < 4096u) {
        uint32_t src = f->data0 + (uint32_t)(c - 2u) * cl, k = cap - o < cl ? cap - o : cl;
        if (src + k > f->size) break;
        up_memcpy(b + o, f->img + src, k); o += k;
        c = fat_next(f, c);
    }
    *got = o;
    return b;
}
static int walk(const fat_t *f, const uint8_t *dir, uint32_t entries, unsigned first, const char *prefix, up_sink_t *s, unsigned depth)
{
    uint32_t i;
    (void)first;
    for (i = 0; i < entries; ++i) {
        const uint8_t *e = dir + i * 32u; char name[13], full[300]; unsigned k, o = 0, attr = e[11];
        if (e[0] == 0) break;
        if (e[0] == 0xe5 || (attr & 8u) || e[0] == '.') continue;
        for (k = 0; k < 8u && e[k] != ' '; ++k) name[o++] = (char)e[k];
        if (e[8] != ' ') { name[o++] = '.'; for (k = 8; k < 11u && e[k] != ' '; ++k) name[o++] = (char)e[k]; }
        name[o] = 0;
        o = 0;
        for (k = 0; prefix[k]; ++k) full[o++] = prefix[k];
        if (o) full[o++] = '/';
        for (k = 0; name[k]; ++k) full[o++] = name[k];
        full[o] = 0;
        up_cleanpath(path, sizeof path, full, o);
        {
            unsigned c = up_le16(e + 26); uint32_t size = up_le32(e + 28), got;
            if (attr & 0x10u) {
                uint8_t *sub; char pre[300]; int r;
                if (depth > 8u) continue;
                if (s->dir(s, path) < 0) return UP_E_ABORT;
                sub = chain(f, c, 0, &got, 1);
                if (!sub) { s->skip(s, path, UP_WHY_MEM); continue; }
                for (k = 0; path[k]; ++k) pre[k] = path[k];
                pre[k] = 0;
                r = walk(f, sub, got / 32u, c, pre, s, depth + 1u);
                up_free(sub);
                if (r < 0) return r;
                continue;
            }
            if (s->listing) { if (s->file(s, path, 0, size) < 0) return UP_E_ABORT; continue; }
            {
                uint8_t *b = size ? chain(f, c, size, &got, 0) : (uint8_t *)up_alloc(1); int r;
                if (!size) got = 0;
                if (!b) { s->skip(s, path, UP_WHY_MEM); continue; }
                if (got != size) { up_free(b); s->skip(s, path, UP_WHY_CORRUPT); continue; }
                r = s->file(s, path, b, size);
                up_free(b);
                if (r < 0) return UP_E_ABORT;
            }
        }
    }
    return 0;
}
static int fat_extract(const uint8_t *img, uint32_t size, up_sink_t *s)
{
    fat_t f; uint32_t root;
    if (size < 512u) return UP_E_FORMAT;
    f.img = img; f.size = size;
    f.bps = up_le16(img + 11); f.spc = img[13]; f.rsv = up_le16(img + 14); f.nfat = img[16];
    f.rootn = up_le16(img + 17); f.total = up_le16(img + 19); f.spf = up_le16(img + 22);
    if (f.bps != 512u || !f.spc || !f.nfat || !f.rootn || !f.spf) return UP_E_FORMAT;
    if (!f.rsv) f.rsv = 1;
    root = (uint32_t)(f.rsv + f.nfat * f.spf) * f.bps;
    f.data0 = root + (uint32_t)f.rootn * 32u;
    if (f.data0 > size) return UP_E_FORMAT;
    return walk(&f, img + root, f.rootn, 0, "", s, 0);
}
int up_msa(const uint8_t *d, uint32_t n, up_sink_t *s)
{
    unsigned spt, sides, t0, t1, t, sd; uint32_t p = 10, track, o = 0, size; uint8_t *img; int r;
    if (n < 10u || up_be16(d) != 0x0e0fu) {
        /* plain .ST image */
        return fat_extract(d, n, s);
    }
    spt = up_be16(d + 2); sides = up_be16(d + 4) + 1u; t0 = up_be16(d + 6); t1 = up_be16(d + 8);
    if (!spt || spt > 64u || sides > 2u || t1 < t0 || t1 > 255u) return UP_E_FORMAT;
    track = spt * 512u;
    size = (uint32_t)(t1 + 1u) * sides * track;
    img = (uint8_t *)up_alloc(size);
    if (!img) return UP_E_MEM;
    up_memset(img, 0, size);
    o = (uint32_t)t0 * sides * track;
    for (t = t0; t <= t1; ++t) for (sd = 0; sd < sides; ++sd) {
        uint32_t len, q = 0;
        if (p + 2u > n) { up_free(img); return UP_E_FORMAT; }
        len = up_be16(d + p); p += 2u;
        if (p + len > n) { up_free(img); return UP_E_FORMAT; }
        if (len == track) up_memcpy(img + o, d + p, track);
        else {
            uint32_t i = 0;
            while (i < len && q < track) {
                uint8_t c = d[p + i++];
                if (c == 0xe5 && i + 3u <= len) {
                    uint8_t v = d[p + i]; uint32_t cnt = up_be16(d + p + i + 1); i += 3u;
                    while (cnt-- && q < track) img[o + q++] = v;
                } else img[o + q++] = c;
            }
        }
        p += len; o += track;
    }
    r = fat_extract(img, size, s);
    up_free(img);
    return r;
}

/* ---- detection + dispatch ---------------------------------------------------------- */
int up_detect(const uint8_t *d, uint32_t n, const char *name)
{
    if (n >= 4u && d[0] == 'P' && d[1] == 'K' && (d[2] == 3 || d[2] == 5)) return UP_ZIP;
    if (n >= 7u && d[0] == 'R' && d[1] == 'a' && d[2] == 'r' && d[3] == '!') return UP_RAR;
    if (n >= 3u && d[0] == 0x1f && d[1] == 0x8b) return UP_GZ;
    if (n >= 24u && up_le32(d + 20) == 0xfdc4a7dcu) return UP_ZOO;
    if (n >= 7u && d[2] == '-' && d[6] == '-' && (d[3] == 'l')) return UP_LZH;
    if (n >= 10u && up_be16(d) == 0x0e0fu) return UP_MSA;
    if (n >= 512u && d[257] == 'u' && d[258] == 's' && d[259] == 't' && d[260] == 'a' && d[261] == 'r') return UP_TAR;
    if (n >= 2u && d[0] == 0x1a && d[1] >= 1 && d[1] <= 9) return UP_ARC;
    if (up_has_ext(name, "TAR")) return UP_TAR;
    if (up_has_ext(name, "ST") && n >= 512u && up_le16(d + 11) == 512u) return UP_MSA;
    return UP_UNKNOWN;
}
const char *up_type_name(int type)
{
    switch (type) {
    case UP_ZIP: return "ZIP"; case UP_GZ: return "GZIP"; case UP_TAR: return "TAR";
    case UP_LZH: return "LZH"; case UP_ARC: return "ARC"; case UP_ZOO: return "ZOO";
    case UP_MSA: return "MSA"; case UP_RAR: return "RAR";
    }
    return "?";
}
int up_run(int type, const uint8_t *d, uint32_t n, const char *archname, up_sink_t *s)
{
#ifdef UP_RAR_ONLY
    (void)archname;
    return type == UP_RAR ? up_rar(d, n, s) : UP_E_FORMAT;
#else
    switch (type) {
    case UP_ZIP: return up_zip(d, n, s);
    case UP_GZ:  return up_gz(d, n, archname, s);
    case UP_TAR: return up_tar(d, n, s);
    case UP_LZH: return up_lzh(d, n, s);
    case UP_ARC: return up_arc(d, n, s);
    case UP_ZOO: return up_zoo(d, n, s);
    case UP_MSA: return up_msa(d, n, s);
    }
    return UP_E_FORMAT;
#endif
}
