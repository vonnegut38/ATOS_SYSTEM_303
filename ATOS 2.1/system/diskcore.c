/* diskcore.c - see diskcore.h.  30.12.2026. */
#include "diskcore.h"

static uint8_t sec[512];
#define ZCHUNK 16u
static uint8_t zbuf[ZCHUNK * 512u];

static void zero(void *p, uint32_t n) { uint8_t *b = p; while (n--) *b++ = 0; }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void pbe32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

const char *dc_fs_name(uint8_t fs)
{
    switch (fs) {
    case DC_FS_EMPTY: return "UNFORMATTED";
    case DC_FS_FAT12: return "FAT12";
    case DC_FS_FAT16: return "FAT16";
    case DC_FS_FAT32: return "FAT32";
    default: return "UNKNOWN";
    }
}

/* file system in a partition: boot sector BPB */
static void probe_fs(dc_io io, void *ctx, dc_part_t *p)
{
    uint32_t bps, spc, res, fats, roots, tot, fsz, data, clusters, i;
    const uint8_t *lab = 0;
    p->fs = DC_FS_UNKNOWN; p->label[0] = 0;
    if (!io(ctx, p->start, 1, sec, 0)) return;
    bps = get16(sec + 11); spc = sec[13]; res = get16(sec + 14); fats = sec[16]; roots = get16(sec + 17);
    tot = get16(sec + 19); if (!tot) tot = get32(sec + 32);
    fsz = get16(sec + 22); if (!fsz) fsz = get32(sec + 36);
    if (bps < 512u || (bps & (bps - 1u)) || !spc || (spc & (spc - 1u)) || !fats || !fsz || !tot) {
        for (i = 0; i < 512u && !sec[i]; ++i) {}
        if (i == 512u) p->fs = DC_FS_EMPTY;
        return;
    }
    data = tot - res - fats * fsz - (roots * 32u + bps - 1u) / bps;
    clusters = data / spc;
    if (clusters < 4085u) { p->fs = DC_FS_FAT12; lab = sec[38] == 0x29 ? sec + 43 : 0; }
    else if (clusters < 65525u) { p->fs = DC_FS_FAT16; lab = sec[38] == 0x29 ? sec + 43 : 0; }
    else { p->fs = DC_FS_FAT32; lab = sec[66] == 0x29 ? sec + 71 : 0; }
    if (lab) {
        for (i = 0; i < 11u; ++i) p->label[i] = (char)(lab[i] >= 32 && lab[i] < 127 ? lab[i] : ' ');
        while (i && p->label[i - 1u] == ' ') --i;
        p->label[i] = 0;
        if (!p->label[0] || (p->label[0] == 'N' && p->label[1] == 'O' && p->label[2] == ' ' && p->label[3] == 'N')) p->label[0] = 0;
    }
}

int dc_read_table(dc_io io, void *ctx, dc_table_t *t)
{
    uint32_t i;
    int ahdi = 0, mbr = 0;
    zero(t, sizeof *t);
    if (!io(ctx, 0, 1, sec, 0)) return 0;
    /* AHDI: an entry with the "exists" bit and a GEM/BGM/F32 id */
    for (i = 0; i < 4u; ++i) {
        const uint8_t *e = sec + 0x1c6 + i * 12u;
        if ((e[0] & 1u) && ((e[1] == 'G' && e[2] == 'E' && e[3] == 'M') || (e[1] == 'B' && e[2] == 'G' && e[3] == 'M') ||
                            (e[1] == 'F' && e[2] == '3' && e[3] == '2'))) ahdi = 1;
    }
    if (sec[510] == 0x55 && sec[511] == 0xaa)
        for (i = 0; i < 4u; ++i) { const uint8_t *e = sec + 0x1be + i * 16u; if (e[4] && get32(e + 12) && !(e[0] & 0x7fu)) mbr = 1; }
    if (ahdi) {
        t->scheme = DC_AHDI; t->disk_sectors = be32(sec + 0x1c2);
        for (i = 0; i < 4u; ++i) {
            const uint8_t *e = sec + 0x1c6 + i * 12u;
            dc_part_t *p = &t->p[i];
            if (!(e[0] & 1u)) continue;
            p->used = 1; p->id[0] = (char)e[1]; p->id[1] = (char)e[2]; p->id[2] = (char)e[3]; p->id[3] = 0;
            p->start = be32(e + 4); p->size = be32(e + 8);
            t->count++;
        }
    } else if (mbr) {
        t->scheme = DC_MBR;
        for (i = 0; i < 4u; ++i) {
            const uint8_t *e = sec + 0x1be + i * 16u;
            dc_part_t *p = &t->p[i];
            if (!e[4] || !get32(e + 12)) continue;
            p->used = 1; p->type = e[4]; p->start = get32(e + 8); p->size = get32(e + 12);
            t->count++;
        }
    } else {
        /* superfloppy: a FAT boot sector at 0 */
        uint32_t bps = get16(sec + 11);
        if ((sec[0] == 0xeb || sec[0] == 0xe9 || sec[0] == 0x60) && bps == 512u && sec[13] && sec[16]) {
            t->scheme = DC_NONE; t->count = 1;
            t->p[0].used = 1; t->p[0].start = 0;
            t->p[0].size = get16(sec + 19) ? get16(sec + 19) : get32(sec + 32);
            t->p[0].flags = 1;                  /* no table: whole device */
        }
    }
    for (i = 0; i < 4u; ++i) if (t->p[i].used) probe_fs(io, ctx, &t->p[i]);
    return 1;
}

int dc_write_table(dc_io io, void *ctx, const dc_table_t *t, uint32_t disk_sectors)
{
    uint32_t i;
    zero(sec, 512);
    if (t->scheme == DC_AHDI) {
        uint32_t sum = 0;
        for (i = 0; i < 4u; ++i) {
            const dc_part_t *p = &t->p[i];
            uint8_t *e = sec + 0x1c6 + i * 12u;
            if (!p->used) continue;
            e[0] = 1;
            if (p->size >= 32768u) { e[1] = 'B'; e[2] = 'G'; e[3] = 'M'; } else { e[1] = 'G'; e[2] = 'E'; e[3] = 'M'; }
            pbe32(e + 4, p->start); pbe32(e + 8, p->size);
        }
        pbe32(sec + 0x1c2, disk_sectors);       /* hd_siz: EmuTOS checks it */
        for (i = 0; i < 510u; i += 2u) sum += (uint32_t)sec[i] << 8 | sec[i + 1];
        sum = (0x1234u - sum) & 0xffffu;        /* as tools/create_ahdi_fat16_image.py */
        sec[510] = (uint8_t)(sum >> 8); sec[511] = (uint8_t)sum;
    } else if (t->scheme == DC_MBR) {
        put32(sec + 440, 0x41544f53u);          /* disk signature "ATOS" */
        for (i = 0; i < 4u; ++i) {
            const dc_part_t *p = &t->p[i];
            uint8_t *e = sec + 0x1be + i * 16u;
            if (!p->used) continue;
            e[0] = 0; e[1] = 0xfe; e[2] = 0xff; e[3] = 0xff; e[4] = p->type ? p->type : 0x0c;
            e[5] = 0xfe; e[6] = 0xff; e[7] = 0xff;
            put32(e + 8, p->start); put32(e + 12, p->size);
        }
        sec[510] = 0x55; sec[511] = 0xaa;
    } else return 0;
    return io(ctx, 0, 1, sec, 1);
}

uint32_t dc_next_start(const dc_table_t *t)
{
    uint32_t i, end = t->scheme == DC_MBR ? DC_MBR_ALIGN : 1u;
    for (i = 0; i < 4u; ++i) if (t->p[i].used && t->p[i].start + t->p[i].size > end) end = t->p[i].start + t->p[i].size;
    if (t->scheme == DC_MBR) end = (end + DC_MBR_ALIGN - 1u) / DC_MBR_ALIGN * DC_MBR_ALIGN;
    return end;
}
uint32_t dc_max_new(const dc_table_t *t, uint32_t disk_sectors)
{
    uint32_t s = dc_next_start(t), m;
    if (t->count >= 4u || !disk_sectors || s >= disk_sectors) return 0;
    m = disk_sectors - s;
    if (t->scheme == DC_AHDI && m > DC_AHDI_MAX_MB * 2048u) m = DC_AHDI_MAX_MB * 2048u;
    if (t->scheme == DC_MBR) m = m / DC_MBR_ALIGN * DC_MBR_ALIGN;
    return m;
}

static int zero_run(dc_io io, void *ctx, uint32_t lba, uint32_t n, void (*progress)(uint32_t, uint32_t),
                    uint32_t *done, uint32_t total)
{
    zero(zbuf, sizeof zbuf);
    while (n) {
        uint32_t k = n > ZCHUNK ? ZCHUNK : n;
        if (!io(ctx, lba, k, zbuf, 1)) return 0;
        lba += k; n -= k; *done += k;
        if (progress) progress(*done, total);
    }
    return 1;
}
static void put_label(uint8_t *p, const char *label)
{
    uint32_t i;
    const char *l = (label && label[0]) ? label : "NO NAME";
    for (i = 0; i < 11u; ++i) {
        char c = *l ? *l++ : ' ';
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        p[i] = (uint8_t)c;
    }
}

int dc_format(dc_io io, void *ctx, uint32_t start, uint32_t size, int fat32, int atari,
              const char *label, uint32_t serial, void (*progress)(uint32_t, uint32_t))
{
    uint32_t spc, res, fsz, clusters, data, done = 0, total, i;
    if (fat32) {
        /* biggest clusters (<= 32 KB) that still give a FAT32 cluster count:
           a small FAT is fast to clear over a slow bus */
        for (spc = 64u; spc >= 1u; spc /= 2u) {
            res = 32u; fsz = 1u;
            for (i = 0; i < 8u; ++i) {
                data = size - res - 2u * fsz;
                clusters = data / spc;
                fsz = ((clusters + 2u) * 4u + 511u) / 512u;
            }
            data = size - res - 2u * fsz; clusters = data / spc;
            if (clusters >= 65525u + 16u && clusters < 0x0ffffff5u) break;
            if (spc == 1u) return -1;
        }
        total = 2u * fsz + spc + 3u;
        /* boot sector */
        zero(sec, 512);
        sec[0] = 0xeb; sec[1] = 0x58; sec[2] = 0x90;
        sec[3] = 'A'; sec[4] = 'T'; sec[5] = 'O'; sec[6] = 'S'; sec[7] = ' '; sec[8] = '2'; sec[9] = '.'; sec[10] = '1';
        put16(sec + 11, 512); sec[13] = (uint8_t)spc; put16(sec + 14, res); sec[16] = 2;
        sec[21] = 0xf8; put16(sec + 24, 63); put16(sec + 26, 255); put32(sec + 28, start); put32(sec + 32, size);
        put32(sec + 36, fsz); put32(sec + 44, 2); put16(sec + 48, 1); put16(sec + 50, 6);
        sec[64] = 0x80; sec[66] = 0x29; put32(sec + 67, serial); put_label(sec + 71, label);
        sec[82] = 'F'; sec[83] = 'A'; sec[84] = 'T'; sec[85] = '3'; sec[86] = '2'; sec[87] = ' '; sec[88] = ' '; sec[89] = ' ';
        sec[510] = 0x55; sec[511] = 0xaa;
        /* clear the reserved area first, then boot + backup */
        if (!zero_run(io, ctx, start, res, 0, &done, total)) return 0;
        if (!io(ctx, start, 1, sec, 1) || !io(ctx, start + 6u, 1, sec, 1)) return 0;
        zero(sec, 512);
        put32(sec, 0x41615252u); put32(sec + 484, 0x61417272u);
        put32(sec + 488, clusters - 1u); put32(sec + 492, 3u); put32(sec + 508, 0xaa550000u);
        if (!io(ctx, start + 1u, 1, sec, 1) || !io(ctx, start + 7u, 1, sec, 1)) return 0;
        /* both FATs and the root directory cluster */
        if (!zero_run(io, ctx, start + res, 2u * fsz, progress, &done, total)) return 0;
        if (!zero_run(io, ctx, start + res + 2u * fsz, spc, progress, &done, total)) return 0;
        zero(sec, 512);
        put32(sec, 0x0ffffff8u); put32(sec + 4, 0x0fffffffu); put32(sec + 8, 0x0fffffffu);   /* clean + root EOC */
        if (!io(ctx, start + res, 1, sec, 1) || !io(ctx, start + res + fsz, 1, sec, 1)) return 0;
        return 1;
    } else {
        uint32_t roots = 512u, rsec = 32u, maxspc = atari ? 32u : 64u;
        res = 1u;
        for (spc = 1u; spc <= maxspc; spc *= 2u) {
            fsz = 1u;
            for (i = 0; i < 8u; ++i) {
                data = size - res - 2u * fsz - rsec;
                clusters = data / spc;
                fsz = ((clusters + 2u) * 2u + 511u) / 512u;
            }
            data = size - res - 2u * fsz - rsec; clusters = data / spc;
            if (clusters < 65525u - 16u) break;
        }
        if (spc > maxspc || clusters < 4085u + 16u) return -1;
        total = 2u * fsz + rsec + 1u;
        zero(sec, 512);
        sec[0] = 0xeb; sec[1] = 0x3c; sec[2] = 0x90;
        if (atari) { sec[3] = 'A'; sec[4] = 'T'; sec[5] = 'A'; sec[6] = 'R'; sec[7] = 'I'; sec[8] = 'B'; sec[9] = 'I'; sec[10] = 'O'; }
        else { sec[3] = 'A'; sec[4] = 'T'; sec[5] = 'O'; sec[6] = 'S'; sec[7] = ' '; sec[8] = '2'; sec[9] = '.'; sec[10] = '1'; }
        put16(sec + 11, 512); sec[13] = (uint8_t)spc; put16(sec + 14, res); sec[16] = 2; put16(sec + 17, roots);
        if (size < 65536u) put16(sec + 19, size); else put32(sec + 32, size);
        sec[21] = 0xf8; put16(sec + 22, fsz); put16(sec + 24, 32); put16(sec + 26, 8); put32(sec + 28, start);
        sec[36] = 0x80; sec[38] = 0x29; put32(sec + 39, serial); put_label(sec + 43, label);
        sec[54] = 'F'; sec[55] = 'A'; sec[56] = 'T'; sec[57] = '1'; sec[58] = '6'; sec[59] = ' '; sec[60] = ' '; sec[61] = ' ';
        sec[510] = 0x55; sec[511] = 0xaa;
        if (!zero_run(io, ctx, start + res, 2u * fsz + rsec, progress, &done, total)) return 0;
        if (!io(ctx, start, 1, sec, 1)) return 0;
        zero(sec, 512);
        sec[0] = 0xf8; sec[1] = 0xff; sec[2] = 0xff; sec[3] = 0xff;   /* clean, no error */
        if (!io(ctx, start + res, 1, sec, 1) || !io(ctx, start + res + fsz, 1, sec, 1)) return 0;
        if (progress) progress(total, total);
        return 1;
    }
}
