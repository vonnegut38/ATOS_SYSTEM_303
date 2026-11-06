/* up_zip.c - ZIP (stored, deflate), GZIP and TAR */
#include "up.h"

static char pathbuf[300];

/* ---- ZIP: walk the central directory ---------------------------------------- */
int up_zip(const uint8_t *d, uint32_t n, up_sink_t *s)
{
    uint32_t eocd = 0, i, cd, entries, k;
    int found = 0;
    if (n < 22u) return UP_E_FORMAT;
    for (i = n - 22u; ; --i) {          /* comment up to 64 KB */
        if (d[i] == 'P' && d[i + 1] == 'K' && d[i + 2] == 5 && d[i + 3] == 6) { eocd = i; found = 1; break; }
        if (i == 0 || n - i > 65557u) break;
    }
    if (!found) return UP_E_FORMAT;
    entries = up_le16(d + eocd + 10);
    cd = up_le32(d + eocd + 16);
    if (cd >= n) return UP_E_FORMAT;
    for (k = 0; k < entries; ++k) {
        uint32_t csize, usize, lho, crc, data; unsigned method, flags, nlen, xlen, clen;
        if (cd + 46u > n || up_le32(d + cd) != 0x02014b50u) return UP_E_FORMAT;
        flags = up_le16(d + cd + 8); method = up_le16(d + cd + 10);
        crc = up_le32(d + cd + 16); csize = up_le32(d + cd + 20); usize = up_le32(d + cd + 24);
        nlen = up_le16(d + cd + 28); xlen = up_le16(d + cd + 30); clen = up_le16(d + cd + 32);
        lho = up_le32(d + cd + 42);
        if (cd + 46u + nlen > n) return UP_E_FORMAT;
        up_cleanpath(pathbuf, sizeof pathbuf, (const char *)d + cd + 46, nlen);
        {
            int isdir = nlen && (d[cd + 46 + nlen - 1] == '/' || d[cd + 46 + nlen - 1] == '\\');
            cd += 46u + nlen + xlen + clen;
            if (!pathbuf[0]) continue;
            if (isdir) { if (s->dir(s, pathbuf) < 0) return UP_E_ABORT; continue; }
        }
        if (csize == 0xffffffffu || usize == 0xffffffffu || lho == 0xffffffffu) { s->skip(s, pathbuf, UP_WHY_METHOD); continue; } /* ZIP64 */
        if (flags & 1u) { s->skip(s, pathbuf, UP_WHY_CRYPT); continue; }
        if (method != 0 && method != 8) { s->skip(s, pathbuf, UP_WHY_METHOD); continue; }
        if (s->listing) { if (s->file(s, pathbuf, 0, usize) < 0) return UP_E_ABORT; continue; }
        if (lho + 30u > n || up_le32(d + lho) != 0x04034b50u) { s->skip(s, pathbuf, UP_WHY_CORRUPT); continue; }
        data = lho + 30u + up_le16(d + lho + 26) + up_le16(d + lho + 28);
        if (data > n || n - data < csize) { s->skip(s, pathbuf, UP_WHY_CORRUPT); continue; }
        {
            uint8_t *out = (uint8_t *)up_alloc(usize + 1u); int r;
            if (s->begin) s->begin(s, pathbuf, usize); 
            if (!out) { s->skip(s, pathbuf, UP_WHY_MEM); continue; }
            if (method == 0) { if (csize != usize) { up_free(out); s->skip(s, pathbuf, UP_WHY_CORRUPT); continue; } up_memcpy(out, d + data, usize); }
            else if (up_inflate(d + data, csize, out, usize, 0) != (int32_t)usize) { up_free(out); s->skip(s, pathbuf, UP_WHY_CORRUPT); continue; }
            if (up_crc32(0, out, usize) != crc) { up_free(out); s->skip(s, pathbuf, UP_WHY_CRC); continue; }
            r = s->file(s, pathbuf, out, usize);
            up_free(out);
            if (r < 0) return UP_E_ABORT;
        }
    }
    return 0;
}

/* ---- TAR -------------------------------------------------------------------- */
static uint32_t octal(const uint8_t *p, unsigned n)
{
    uint32_t v = 0; unsigned i = 0;
    while (i < n && (p[i] == ' ' || p[i] == 0)) ++i;
    for (; i < n && p[i] >= '0' && p[i] <= '7'; ++i) v = (v << 3) | (uint32_t)(p[i] - '0');
    return v;
}
int up_tar(const uint8_t *d, uint32_t n, up_sink_t *s)
{
    uint32_t pos = 0; char longname[256]; int have_long = 0;
    while (pos + 512u <= n) {
        const uint8_t *h = d + pos; uint32_t size, k; char t;
        for (k = 0; k < 512u && !h[k]; ++k) {}
        if (k == 512u) break;                      /* end blocks */
        {   /* header checksum: sum of all bytes, the field counted as spaces */
            uint32_t sum = 0, want = octal(h + 148, 8);
            for (k = 0; k < 512u; ++k) sum += (k >= 148u && k < 156u) ? 32u : h[k];
            if (sum != want) return pos ? 0 : UP_E_FORMAT;
        }
        size = octal(h + 124, 12); t = (char)h[156];
        pos += 512u;
        if (size > n - pos) return UP_E_FORMAT;
        if (t == 'L') {                            /* GNU long name */
            uint32_t l = size < 255u ? size : 255u;
            up_memcpy(longname, d + pos, l); longname[l] = 0; have_long = 1;
            pos += (size + 511u) & ~511u;
            continue;
        }
        if (have_long) up_cleanpath(pathbuf, sizeof pathbuf, longname, up_strlen(longname));
        else {
            char full[260]; unsigned o = 0;
            if (h[257] == 'u' && h[258] == 's' && h[259] == 't' && h[260] == 'a' && h[261] == 'r' && h[345]) {
                for (k = 0; k < 155u && h[345 + k]; ++k) full[o++] = (char)h[345 + k];
                full[o++] = '/';
            }
            for (k = 0; k < 100u && h[k]; ++k) full[o++] = (char)h[k];
            up_cleanpath(pathbuf, sizeof pathbuf, full, o);
        }
        have_long = 0;
        if (pathbuf[0]) {
            if (t == '5') { if (s->dir(s, pathbuf) < 0) return UP_E_ABORT; }
            else if (t == '0' || t == 0 || t == '7') {
                if (s->file(s, pathbuf, s->listing ? 0 : d + pos, size) < 0) return UP_E_ABORT;
            } else if (t != 'x' && t != 'g') s->skip(s, pathbuf, UP_WHY_METHOD);   /* links, devices */
        }
        pos += (size + 511u) & ~511u;
    }
    return 0;
}

/* ---- GZIP ------------------------------------------------------------------- */
static int looks_tar(const uint8_t *d, uint32_t n)
{
    return n >= 512u && d[257] == 'u' && d[258] == 's' && d[259] == 't' && d[260] == 'a' && d[261] == 'r';
}
int up_gz(const uint8_t *d, uint32_t n, const char *archname, up_sink_t *s)
{
    uint32_t p = 10, isize, crc; unsigned flg; char name[128]; int r, tar;
    uint8_t *out;
    if (n < 18u || d[0] != 0x1f || d[1] != 0x8b || d[2] != 8) return UP_E_FORMAT;
    flg = d[3];
    name[0] = 0;
    if (flg & 4u) { if (p + 2u > n) return UP_E_FORMAT; p += 2u + up_le16(d + p); }
    if (flg & 8u) { unsigned k = 0; while (p < n && d[p]) { if (k + 1u < sizeof name) name[k++] = (char)d[p]; ++p; } name[k] = 0; ++p; }
    if (flg & 16u) { while (p < n && d[p]) ++p; ++p; }
    if (flg & 2u) p += 2u;
    if (p >= n - 8u) return UP_E_FORMAT;
    isize = up_le32(d + n - 4); crc = up_le32(d + n - 8);
    if (!name[0]) {                                /* archive name minus .GZ, .TGZ -> .TAR */
        const char *b = archname; unsigned k = 0, dot = 0;
        for (; *archname; ++archname) if (*archname == '\\' || *archname == '/' || *archname == ':') b = archname + 1;
        for (; b[k] && k + 5u < sizeof name; ++k) { name[k] = b[k]; if (b[k] == '.') dot = k; }
        name[k] = 0;
        if (dot) { if (up_has_ext(name, "TGZ")) { name[dot + 1] = 'T'; name[dot + 2] = 'A'; name[dot + 3] = 'R'; } else name[dot] = 0; }
    }
    up_cleanpath(pathbuf, sizeof pathbuf, name, up_strlen(name));
    tar = up_has_ext(name, "TAR");
    if (s->listing && !tar) return s->file(s, pathbuf, 0, isize) < 0 ? UP_E_ABORT : 0;
    if (s->begin) s->begin(s, pathbuf, isize); 
    out = (uint8_t *)up_alloc(isize + 1u);
    if (!out) { s->skip(s, pathbuf, UP_WHY_MEM); return 0; }
    if (up_inflate(d + p, n - 8u - p, out, isize, 0) != (int32_t)isize) { up_free(out); s->skip(s, pathbuf, UP_WHY_CORRUPT); return 0; }
    if (up_crc32(0, out, isize) != crc) { up_free(out); s->skip(s, pathbuf, UP_WHY_CRC); return 0; }
    if (tar || looks_tar(out, isize)) r = up_tar(out, isize, s);
    else r = s->file(s, pathbuf, out, isize) < 0 ? UP_E_ABORT : 0;
    up_free(out);
    return r;
}
