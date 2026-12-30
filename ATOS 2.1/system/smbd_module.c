/* SMBD.SYS - SMB2 file server: a folder of the Atari as a network drive in
 * Windows ("Map network drive" \\MEGAST\ATARI or \\192.168.1.50\ATARI).
 * 30.12.2026.
 *
 * Transport: TCP port 445 from NET.SYS (listen/accept), at most SMBD_CONNS
 * clients at a time.  Dialects 2.0.2 / 2.1 (Windows 7 ... 11 speak them).
 * Logon: SPNEGO + NTLMv2 checked against USER= / PASSWORD= of the
 * configuration, NTLM key exchange (RC4), every reply signed with
 * HMAC-SHA256, signed requests verified.  No guest access.
 * Files: through the kernel's FILE service (the boot volume, 8.3 names).
 * A file opened for writing is kept in memory and saved when it is closed or
 * flushed (the FAT layer replaces a file in one step, it cannot grow one in
 * place).  Long names are refused with STATUS_OBJECT_NAME_INVALID.
 *
 * Configuration: \SYSTEM\SMBD.CFG
 *   ENABLE=1  NAME=ATARI  PATH=C:\  READONLY=0  USER=atari  PASSWORD=...
 *   PORT=445 (tests)  COMPUTER=MEGAST (default: HOSTNAME of NET.CFG)
 *
 * Position independent, 68020+, no initialised pointer tables. */
#include "kernel_module.h"
#include "kernel_timer.h"
#include "kernel_net_service.h"
#include "kernel_files.h"
#include "smb_crypto.h"

int smbd_module_main(const kernel_module_api_t *api);

#define KERNEL_SERVICE_SMBD 0x534d4244UL   /* "SMBD" */
#define SMBD_MAGIC 0x534d4431UL
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    void (*poll)(void);
    int (*reload)(void);                     /* re-read SMBD.CFG; 0 = sharing off */
    const uint32_t *stats;                   /* [0] connections [1] logons [2] failed logons [3] requests [4] bytes read [5] bytes written */
    int (*status)(char *text, uint32_t cap); /* "\\MEGAST\ATARI = C:\ (1 client)" */
} kernel_smbd_service_t;

static const kernel_module_api_t *kapi;
static const kernel_net_service_t *net;
static const kernel_files_service_t *fs;
static const kernel_timer_service_t *timer;
static kernel_smbd_service_t svc;
static uint32_t stats[6];
static uint32_t hz = 50u;

/* --- configuration ----------------------------------------------------------- */
static uint8_t cfg_enable, cfg_readonly;
static char cfg_name[16], cfg_path[48], cfg_user[32], cfg_pass[48], cfg_computer[16];
static uint16_t cfg_port = 445;

/* --- helpers ------------------------------------------------------------------- */
static void mcopy(void *d, const void *s, uint32_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; }
static void mmove(void *d, const void *s, uint32_t n)
{ uint8_t *a = d; const uint8_t *b = s; if (a < b) while (n--) *a++ = *b++; else { a += n; b += n; while (n--) *--a = *--b; } }
static void mzero(void *d, uint32_t n) { uint8_t *a = d; while (n--) *a++ = 0; }
static int mequal(const void *x, const void *y, uint32_t n) { const uint8_t *a = x, *b = y; while (n--) if (*a++ != *b++) return 0; return 1; }
static uint16_t l16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t l32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t l64(const uint8_t *p) { return (uint64_t)l32(p) | (uint64_t)l32(p + 4) << 32; }
static void s16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void s32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void s64(uint8_t *p, uint64_t v) { s32(p, (uint32_t)v); s32(p + 4, (uint32_t)(v >> 32)); }
static char upc(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
static int eq_ci(const char *a, const char *b) { while (*a && *b) { if (upc(*a) != upc(*b)) return 0; ++a; ++b; } return !*a && !*b; }
static uint32_t slen(const char *s) { uint32_t n = 0; while (s[n]) ++n; return n; }
static uint32_t now(void) { if (timer->poll) (void)timer->poll(); return timer->ticks(); }
static uint16_t char_ucs(char c);
static uint32_t to_u16(uint8_t *o, const char *s, int upper)
{
    uint32_t n = 0;
    for (; *s; ++s) { uint16_t c = upper ? (uint16_t)(uint8_t)upc(*s) : char_ucs(*s); o[n++] = (uint8_t)c; o[n++] = (uint8_t)(c >> 8); }
    return n;
}
static int u16_eq_ci(const uint8_t *u, uint32_t bytes, const char *s)
{
    uint32_t i, n = slen(s);
    if (bytes != 2u * n) return 0;
    for (i = 0; i < n; ++i) if (u[2 * i + 1] || upc((char)u[2 * i]) != upc(s[i])) return 0;
    return 1;
}

/* --- time: FAT date/time <-> FILETIME --------------------------------------------- */
static uint64_t ft_of_dos(uint32_t dt)
{
    static const uint16_t mdays[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    uint32_t date = dt >> 16, t = dt & 0xffffu, y, m, d, days;
    if (!date) date = (26u << 9) | (1u << 5) | 1u;            /* 2006-01-01 when unknown */
    y = 1980u + (date >> 9); m = (date >> 5) & 15u; d = date & 31u;
    if (m < 1u || m > 12u) m = 1;
    if (!d) d = 1;
    days = (y - 1980u) * 365u + (y - 1977u) / 4u + mdays[m - 1u] + d - 1u;
    if (m > 2u && (y % 4u) == 0u) ++days;
    return ((uint64_t)days * 86400u + (t >> 11) * 3600u + ((t >> 5) & 63u) * 60u + (t & 31u) * 2u + 11960035200ULL) * 10000000ULL;
}

/* --- connections --------------------------------------------------------------- */
#define SMBD_CONNS 2u
#define IOBUF (65536u + 4096u)
#define HDR 64u
typedef struct {
    int sock;                          /* NET.SYS handle, 0 = free */
    uint8_t *rx, *tx;
    uint32_t rx_len;
    uint32_t last_io;
    uint8_t raw_ntlm, authed, signing, ntlm_stage;
    uint16_t dialect;
    uint8_t session[8];
    uint8_t key[16];
    uint8_t chal[8];
    uint32_t ntlm_flags;
} conn_t;
static conn_t conns[SMBD_CONNS];
static int listener;
static uint32_t session_counter = 0x41540000u, rnd_state = 0x1985u;
static uint8_t server_guid[16];

/* --- open files ------------------------------------------------------------------- */
#define HANDLES 24u
#define KPATH 300u                       /* kernel path: long names */
typedef struct {
    uint8_t used, conn, is_dir, delete_on_close, dirty, writable, tid;
    uint8_t attr, any;
    uint16_t gen;
    uint32_t size, dt;
    char path[KPATH];                  /* kernel path */
    uint8_t *wbuf;                     /* write buffer (whole file), 0 = none */
    uint32_t wcap;
    uint32_t dir_pos;                  /* next directory entry index */
    char pattern[16];
} handle_t;
static handle_t *handles;              /* HANDLES, kernel memory (keeps BSS small for PC16) */
static uint16_t gen_counter = 1;

/* directory cache (one directory listed at a time) */
#define DIR_MAX 512u
typedef struct { char sname[13]; uint8_t attr; uint16_t noff; uint32_t size, dt; } dirent_t;
#define NAMES_BYTES 65536u
static dirent_t *dcache;
static char *dnames;                     /* long names of the cached directory */
static uint32_t dnames_used;
static uint32_t dcache_count;
static int dcache_owner = -1;
static uint16_t dcache_gen;

static uint32_t rnd(void)
{
    rnd_state ^= now() * 2654435761u; rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5;
    return rnd_state;
}

static int long_ok(void) { return fs->size >= sizeof(*fs) && fs->list_long != 0; }

/* --- status codes -------------------------------------------------------------- */
#define ST_OK 0x00000000u
#define ST_MORE_PROCESSING 0xc0000016u
#define ST_NO_MORE_FILES 0x80000006u
#define ST_BUFFER_OVERFLOW 0x80000005u
#define ST_INVALID_PARAMETER 0xc000000du
#define ST_NO_SUCH_FILE 0xc000000fu
#define ST_INVALID_DEVICE_REQUEST 0xc0000010u
#define ST_END_OF_FILE 0xc0000011u
#define ST_ACCESS_DENIED 0xc0000022u
#define ST_OBJECT_NAME_INVALID 0xc0000033u
#define ST_OBJECT_NAME_NOT_FOUND 0xc0000034u
#define ST_OBJECT_NAME_COLLISION 0xc0000035u
#define ST_OBJECT_PATH_NOT_FOUND 0xc000003au
#define ST_LOGON_FAILURE 0xc000006du
#define ST_DISK_FULL 0xc000007fu
#define ST_INSUFFICIENT_RESOURCES 0xc000009au
#define ST_MEDIA_WRITE_PROTECTED 0xc00000a2u
#define ST_FILE_IS_A_DIRECTORY 0xc00000bau
#define ST_NOT_SUPPORTED 0xc00000bbu
#define ST_BAD_NETWORK_NAME 0xc00000ccu
#define ST_DIRECTORY_NOT_EMPTY 0xc0000101u
#define ST_NOT_A_DIRECTORY 0xc0000103u
#define ST_FS_DRIVER_REQUIRED 0xc000019cu
#define ST_USER_SESSION_DELETED 0xc0000203u
#define ST_FILE_CLOSED 0xc0000128u
#define ST_INFO_LENGTH_MISMATCH 0xc0000004u
#define ST_INVALID_INFO_CLASS 0xc0000003u
#define ST_NETWORK_NAME_DELETED 0xc00000c9u
#define ST_IO_DEVICE_ERROR 0xc0000185u
static uint32_t fs_status(int r)
{
    switch (r) {
    case -1: return ST_OBJECT_NAME_NOT_FOUND;
    case -2: return ST_OBJECT_NAME_INVALID;
    case -3: return ST_OBJECT_NAME_COLLISION;
    case -4: return ST_DISK_FULL;
    case -5: return ST_DIRECTORY_NOT_EMPTY;
    case -6: return ST_MEDIA_WRITE_PROTECTED;
    default: return ST_IO_DEVICE_ERROR;
    }
}

/* --- names ------------------------------------------------------------------------ */
/* Atari character set 0x80-0xA5 <-> Unicode (the kernel's long names use it) */
static const uint16_t atari_ucs[38] = {
    0x00C7,0x00FC,0x00E9,0x00E2,0x00E4,0x00E0,0x00E5,0x00E7,0x00EA,0x00EB,0x00E8,0x00EF,0x00EE,0x00EC,0x00C4,0x00C5,
    0x00C9,0x00E6,0x00C6,0x00F4,0x00F6,0x00F2,0x00FB,0x00F9,0x00FF,0x00D6,0x00DC,0x00A2,0x00A3,0x00A5,0x00DF,0x0192,
    0x00E1,0x00ED,0x00F3,0x00FA,0x00F1,0x00D1};
static char ucs_char(uint16_t u)
{
    uint32_t i;
    if (u >= 0x20u && u < 0x7fu) return (char)u;
    for (i = 0; i < 38u; ++i) if (atari_ucs[i] == u) return (char)(0x80u + i);
    return '_';
}
static uint16_t char_ucs(char c)
{
    uint8_t b = (uint8_t)c;
    if (b < 0x80u) return b;
    return b < 0x80u + 38u ? atari_ucs[b - 0x80u] : '_';
}
static int valid83(const char *s, uint32_t n)
{
    uint32_t i, b = 0, e = 0, dot = 0;
    if (!n || (n == 1 && s[0] == '.') || (n == 2 && s[0] == '.' && s[1] == '.')) return 0;
    for (i = 0; i < n; ++i) {
        char c = s[i];
        if (c == '.') { if (dot++ || !b) return 0; continue; }
        if ((unsigned char)c <= ' ' || (unsigned char)c > 126 || c == '"' || c == '*' || c == '+' || c == ',' || c == '/' ||
            c == ':' || c == ';' || c == '<' || c == '=' || c == '>' || c == '?' || c == '[' || c == '\\' || c == ']' || c == '|')
            return 0;
        if (dot) { if (++e > 3u) return 0; } else if (++b > 8u) return 0;
    }
    return !dot || e > 0;
}
/* SMB name (UTF-16, '\' separated, relative to the share) -> kernel path.
   Long names when the kernel has them (case kept), else 8.3 only.
   0 ok, else a status. */
static uint32_t make_path(char *out, uint32_t cap, const uint8_t *u, uint32_t bytes)
{
    uint32_t o = 0, i = 0, n = bytes / 2u, k;
    const char *r = cfg_path;
    static char comp[260];
    int lng = long_ok();
    while (*r && o + 1u < cap) out[o++] = upc(*r++);
    while (o > 3u && out[o - 1] == '\\') --o;                  /* "C:\DIR\" -> "C:\DIR" */
    if (o == 2u) out[o++] = '\\';                              /* "C:" -> "C:\" */
    out[o] = 0;
    while (i < n) {
        uint32_t c = 0;
        while (i < n && (l16(u + 2 * i) == '\\' || l16(u + 2 * i) == '/')) ++i;
        if (i >= n) break;
        while (i < n && l16(u + 2 * i) != '\\' && l16(u + 2 * i) != '/') {
            uint16_t ch = l16(u + 2 * i++);
            if (ch == ':') return ST_OBJECT_NAME_NOT_FOUND;    /* alternate data streams */
            if (ch == 0) break;
            if (c >= 255u) return ST_OBJECT_NAME_INVALID;
            if (ch < 32u || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') return ST_OBJECT_NAME_INVALID;
            if (ch > 126u) { if (!lng) return ST_OBJECT_NAME_INVALID; comp[c++] = ucs_char(ch); continue; }
            comp[c++] = (char)ch;
        }
        if (!c) continue;
        if (!lng && !valid83(comp, c)) return ST_OBJECT_NAME_INVALID;
        if (o + c + 2u >= cap) return ST_OBJECT_NAME_INVALID;
        if (out[o - 1] != '\\') out[o++] = '\\';
        for (k = 0; k < c; ++k) out[o++] = lng ? comp[k] : upc(comp[k]);
        out[o] = 0;
    }
    return 0;
}
static int is_root(const char *p)
{
    char tmp[64]; uint32_t o = 0; const char *r = cfg_path;
    while (*r && o + 1u < sizeof tmp) tmp[o++] = upc(*r++);
    while (o > 3u && tmp[o - 1] == '\\') --o;
    if (o == 2u) tmp[o++] = '\\';
    tmp[o] = 0;
    for (o = 0; tmp[o] && upc(p[o]) == tmp[o]; ++o) {}
    return !tmp[o] && !p[o];
}
static void split_parent(const char *p, char *parent, char *leaf)
{
    uint32_t n = slen(p), cut = 0, i;
    for (i = 0; i < n; ++i) if (p[i] == '\\') cut = i;
    for (i = 0; i < cut; ++i) parent[i] = p[i];
    if (cut == 2u) parent[cut++] = '\\';                       /* "C:\" */
    parent[cut] = 0;
    for (i = 0, cut = 0; p[i]; ++i) if (p[i] == '\\') cut = i + 1;
    for (i = 0; p[cut + i] && i < 255u; ++i) leaf[i] = p[cut + i];
    leaf[i] = 0;
}
/* one listing, both kernels: entries go to on_entry(short, long, ...) */
typedef int (*entry_fn)(const char *sn, const char *ln, uint32_t size, uint32_t attr, uint32_t dt, void *ctx);
static entry_fn list_fn;
static void *list_ctx;
static int list_short(const char *name, uint32_t size, uint32_t attr, uint32_t dt, void *ctx)
{ (void)ctx; return list_fn(name, name, size, attr, dt, list_ctx); }
static int fs_list(const char *path, entry_fn fn, void *ctx)
{
    list_fn = fn; list_ctx = ctx;
    if (long_ok()) return fs->list_long(path, (kfiles_list_long_cb)fn, ctx);
    return fs->list(path, list_short, 0);
}
/* stat with date: the size/attributes come from the parent listing */
typedef struct { const char *want; uint32_t size, dt; uint8_t attr, found; } find_t;
static int find_cb(const char *sn, const char *ln, uint32_t size, uint32_t attr, uint32_t dt, void *ctx)
{
    find_t *f = ctx;
    if (!eq_ci(ln, f->want) && !eq_ci(sn, f->want)) return 1;
    f->size = size; f->attr = (uint8_t)attr; f->dt = dt; f->found = 1;
    return 0;
}
static int stat_full(const char *path, uint32_t *size, uint8_t *attr, uint32_t *dt)
{
    static char parent[KPATH], leaf[256];
    find_t f;
    if (is_root(path)) { *size = 0; *attr = 0x10; *dt = 0; return 0; }
    if (path[0] && path[1] == ':' && path[2] == '\\' && !path[3]) { *size = 0; *attr = 0x10; *dt = 0; return 0; }
    split_parent(path, parent, leaf);
    mzero(&f, sizeof f); f.want = leaf;
    if (fs_list(parent, find_cb, &f) < 0) return -2;           /* parent missing */
    if (!f.found) return -1;
    *size = (f.attr & 0x10) ? 0 : f.size; *attr = f.attr; *dt = f.dt;
    return 0;
}
static int dir_cb(const char *sn, const char *ln, uint32_t size, uint32_t attr, uint32_t dt, void *ctx)
{
    dirent_t *e;
    uint32_t i, n = slen(ln);
    (void)ctx;
    if (dcache_count >= DIR_MAX || dnames_used + n + 1u > NAMES_BYTES) return 0;
    if (ln[0] == '.' && (!ln[1] || (ln[1] == '.' && !ln[2]))) return 1;
    e = &dcache[dcache_count++];
    for (i = 0; sn[i] && i < 12u; ++i) e->sname[i] = sn[i];
    e->sname[i] = 0;
    e->noff = (uint16_t)dnames_used;
    for (i = 0; i <= n; ++i) dnames[dnames_used + i] = ln[i];
    dnames_used += n + 1u;
    e->attr = (uint8_t)attr; e->size = (attr & 0x10) ? 0 : size; e->dt = dt;
    return 1;
}
static int dcache_fill(const char *path)
{
    dcache_owner = -1; dcache_count = 0; dnames_used = 0;
    return fs_list(path, dir_cb, 0);
}
static int dir_entries_empty(const char *path)
{
    if (dcache_fill(path) < 0) return 1;
    return dcache_count == 0;
}
static int wild_match(const char *p, const char *n)
{
    /* '*' any run, '?' one char; DOS '<' '>' '"' work like '*' '?' '.' and a
       trailing '.' or '?' may match nothing ("*.*" matches "README") */
    for (;;) {
        char c = *p;
        if (c == '<') c = '*'; else if (c == '>') c = '?'; else if (c == '"') c = '.';
        if (!c) return !*n;
        if (c == '*') {
            ++p;
            if (!*p) return 1;
            for (;;) { if (wild_match(p, n)) return 1; if (!*n) return 0; ++n; }
        }
        if (!*n) { if (c == '.' || c == '?') { ++p; continue; } return 0; }
        if (c != '?' && upc(c) != upc(*n)) return 0;
        ++p; ++n;
    }
}

/* --- configuration file ------------------------------------------------------------ */
static void cfg_set(char *dst, uint32_t cap, const char *v, uint32_t n)
{ uint32_t i; for (i = 0; i < n && i + 1u < cap; ++i) dst[i] = v[i]; dst[i] = 0; }
static int key_is(const char *k, uint32_t kl, const char *want)
{ uint32_t i; for (i = 0; i < kl; ++i) if (upc(k[i]) != want[i]) return 0; return want[kl] == 0; }
static int load_config(void)
{
    static const char name[11] = {'S','M','B','D',' ',' ',' ',' ','C','F','G'};
    static char text[1024];
    uint32_t size = 0, i = 0;
    cfg_enable = 0; cfg_readonly = 0; cfg_port = 445;
    cfg_set(cfg_name, sizeof cfg_name, "ATARI", 5); cfg_set(cfg_path, sizeof cfg_path, "C:\\", 3);
    cfg_user[0] = cfg_pass[0] = cfg_computer[0] = 0;
    if (!kapi->system_file_size || !kapi->load_system_file) return 0;
    if (!kapi->system_file_size(name, &size) || !size || size >= sizeof text) return 0;
    if (!kapi->load_system_file(name, text, sizeof text - 1u, &size)) return 0;
    text[size] = 0;
    while (i < size) {
        uint32_t a = i, eq = 0, e, kl, vl;
        const char *k, *v;
        while (i < size && text[i] != '\n' && text[i] != '\r') { if (!eq && text[i] == '=') eq = i; ++i; }
        e = i;
        while (i < size && (text[i] == '\n' || text[i] == '\r')) ++i;
        if (!eq || text[a] == '#' || text[a] == ';') continue;
        k = text + a; kl = eq - a; v = text + eq + 1; vl = e - eq - 1;
        while (kl && k[kl - 1] == ' ') --kl;
        while (vl && *v == ' ') { ++v; --vl; }
        while (vl && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) --vl;
        if (key_is(k, kl, "ENABLE")) cfg_enable = (uint8_t)(vl && v[0] != '0' && v[0] != 'N' && v[0] != 'n');
        else if (key_is(k, kl, "READONLY")) cfg_readonly = (uint8_t)(vl && v[0] != '0' && v[0] != 'N' && v[0] != 'n');
        else if (key_is(k, kl, "NAME") && vl) cfg_set(cfg_name, sizeof cfg_name, v, vl);
        else if (key_is(k, kl, "PATH") && vl) cfg_set(cfg_path, sizeof cfg_path, v, vl);
        else if (key_is(k, kl, "USER")) cfg_set(cfg_user, sizeof cfg_user, v, vl);
        else if (key_is(k, kl, "PASSWORD")) cfg_set(cfg_pass, sizeof cfg_pass, v, vl);
        else if (key_is(k, kl, "COMPUTER")) cfg_set(cfg_computer, sizeof cfg_computer, v, vl);
        else if (key_is(k, kl, "PORT")) { uint32_t p = 0, j; for (j = 0; j < vl; ++j) if (v[j] >= '0' && v[j] <= '9') p = p * 10u + (uint32_t)(v[j] - '0'); if (p && p < 65536u) cfg_port = (uint16_t)p; }
    }
    if (!cfg_computer[0]) {
        const char *h = (net->size >= sizeof(*net) && net->hostname) ? net->hostname : "ATARI";
        cfg_set(cfg_computer, sizeof cfg_computer, h, slen(h));
    }
    { uint32_t j; for (j = 0; cfg_computer[j]; ++j) cfg_computer[j] = upc(cfg_computer[j]); }
    if (!cfg_path[0] || cfg_path[1] != ':') cfg_set(cfg_path, sizeof cfg_path, "C:\\", 3);
    return cfg_enable && cfg_user[0];                          /* never without a password check */
}

/* --- handles ---------------------------------------------------------------------- */
static void free_wbuf(handle_t *h) { if (h->wbuf) kapi->free(h->wbuf, 0x010du); h->wbuf = 0; h->wcap = 0; }
static uint32_t flush_handle(handle_t *h)
{
    int r;
    if (!h->dirty || !h->wbuf) return ST_OK;
    r = fs->save(h->path, h->wbuf, h->size);
    if (r < 0) return fs_status(r);
    h->dirty = 0; stats[5] += h->size;
    return ST_OK;
}
static int ensure_wbuf(handle_t *h, uint32_t need)
{
    uint8_t *nb; uint32_t cap;
    if (h->wbuf && need <= h->wcap) return 1;
    if (need > 32u * 1024u * 1024u) return 0;
    cap = h->wcap ? h->wcap : 16384u;
    while (cap < need) cap *= 2u;
    nb = (uint8_t *)kapi->alloc(cap, 16u, 0x010du, 3u, 1);
    if (!nb) return 0;
    if (h->wbuf) { mcopy(nb, h->wbuf, h->size); kapi->free(h->wbuf, 0x010du); }
    else if (h->size) {                                          /* first write: load the file */
        uint32_t at = 0;
        while (at < h->size) {
            int32_t g = fs->read(h->path, at, nb + at, h->size - at);
            if (g <= 0) { kapi->free(nb, 0x010du); return 0; }
            at += (uint32_t)g;
        }
    }
    h->wbuf = nb; h->wcap = cap;
    return 1;
}
static void close_handle(int i)
{
    handle_t *h = &handles[i];
    if (!h->used) return;
    (void)flush_handle(h);
    free_wbuf(h);
    if (h->delete_on_close) (void)fs->remove(h->path);
    if (dcache_owner == i) dcache_owner = -1;
    h->used = 0;
}
static handle_t *handle_of(conn_t *c, const uint8_t *fid, int *index)
{
    uint32_t i = l32(fid), g = l32(fid + 4);
    if (i >= HANDLES || !handles[i].used || handles[i].gen != (uint16_t)g || &conns[handles[i].conn] != c) return 0;
    if (index) *index = (int)i;
    return &handles[i];
}
static void put_fid(uint8_t *p, int i)
{ s32(p, (uint32_t)i); s32(p + 4, handles[i].gen); s32(p + 8, (uint32_t)i); s32(p + 12, handles[i].gen); }

/* --- SPNEGO ------------------------------------------------------------------------- */
static const uint8_t oid_spnego[8] = {0x06, 0x06, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x02};
static const uint8_t oid_ntlm[12] = {0x06, 0x0a, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x02, 0x02, 0x0a};
static uint32_t der_hdr(uint8_t *o, uint8_t tag, uint32_t n)
{
    o[0] = tag;
    if (n < 128u) { o[1] = (uint8_t)n; return 2; }
    if (n < 256u) { o[1] = 0x81; o[2] = (uint8_t)n; return 3; }
    o[1] = 0x82; o[2] = (uint8_t)(n >> 8); o[3] = (uint8_t)n; return 4;
}
/* wraps buf[0..n) in place with tag; returns new length (buf must have room) */
static uint32_t der_wrap(uint8_t *buf, uint8_t tag, uint32_t n)
{
    uint8_t h[4]; uint32_t k = der_hdr(h, tag, n);
    mmove(buf + k, buf, n); mcopy(buf, h, k);
    return n + k;
}
/* NEGOTIATE response hint: NegTokenInit with mechTypes {NTLMSSP} */
static uint32_t spnego_hint(uint8_t *o)
{
    uint32_t n;
    mcopy(o, oid_ntlm, 12); n = 12;
    n = der_wrap(o, 0x30, n); n = der_wrap(o, 0xa0, n);        /* mechTypes */
    n = der_wrap(o, 0x30, n); n = der_wrap(o, 0xa0, n);        /* NegTokenInit */
    mmove(o + 8, o, n); mcopy(o, oid_spnego, 8); n += 8;
    return der_wrap(o, 0x60, n);
}
/* NegTokenResp { negState, supportedMech?, responseToken? } */
static uint32_t spnego_resp(uint8_t *o, unsigned state, int with_mech, const uint8_t *tok, uint32_t tn)
{
    uint32_t n = 0, k;
    o[n++] = 0xa0; o[n++] = 3; o[n++] = 0x0a; o[n++] = 1; o[n++] = (uint8_t)state;
    if (with_mech) { o[n++] = 0xa1; o[n++] = 12; mcopy(o + n, oid_ntlm, 12); n += 12; }
    if (tn) {
        uint8_t *t = o + n;
        mcopy(t, tok, tn); k = der_wrap(t, 0x04, tn); k = der_wrap(t, 0xa2, k);
        n += k;
    }
    n = der_wrap(o, 0x30, n);
    return der_wrap(o, 0xa1, n);
}
static const uint8_t *find_ntlmssp(const uint8_t *p, uint32_t n)
{
    uint32_t i;
    for (i = 0; i + 12u <= n; ++i)
        if (p[i] == 'N' && p[i + 1] == 'T' && p[i + 2] == 'L' && p[i + 3] == 'M' && p[i + 4] == 'S' &&
            p[i + 5] == 'S' && p[i + 6] == 'P' && p[i + 7] == 0) return p + i;
    return 0;
}

/* --- SMB2 reply building ------------------------------------------------------------- */
static uint8_t *req;                  /* current request header */
static uint32_t req_len;              /* bytes of this request (to NextCommand) */
static uint8_t *rsp;                  /* current reply header (in tx) */
static uint32_t rsp_status;
static conn_t *cur;
static int related_fid = -1;           /* compound: FileId of the previous CREATE */

static uint8_t *reply(unsigned structure)
{
    uint8_t *b = rsp + HDR;
    mzero(b, 16); s16(b, structure);
    return b;
}
static uint32_t error_body(uint32_t status)
{
    uint8_t *b = rsp + HDR;
    rsp_status = status;
    mzero(b, 9); s16(b, 9);
    return 9;
}

/* --- commands ----------------------------------------------------------------------- */
static uint32_t do_negotiate(void)
{
    uint8_t *q = req + HDR, *b;
    uint32_t i, count = l16(q + 2), best = 0, n;
    for (i = 0; i < count && 36u + 2u * i + 2u <= req_len - HDR; ++i) {
        uint32_t d = l16(q + 36 + 2 * i);
        if ((d == 0x0202u || d == 0x0210u) && d > best) best = d;
    }
    if (!best) return error_body(ST_NOT_SUPPORTED);
    cur->dialect = (uint16_t)best;
    b = reply(65);
    s16(b + 2, 0x01);                          /* signing enabled */
    s16(b + 4, best);
    mcopy(b + 8, server_guid, 16);
    s32(b + 24, 0);                            /* capabilities */
    s32(b + 28, 65536u); s32(b + 32, 65536u); s32(b + 36, 65536u);
    s64(b + 40, ft_of_dos(0) + (uint64_t)now() * 200000u); s64(b + 48, 0);
    n = spnego_hint(b + 64);
    s16(b + 56, HDR + 64); s16(b + 58, n);
    return 64u + n;
}
/* SMB1 NEGOTIATE with "SMB 2.???" / "SMB 2.002": answer in SMB2 */
static uint32_t do_smb1_negotiate(const uint8_t *m, uint32_t len)
{
    uint32_t i, two = 0, wild = 0;
    uint8_t *b;
    uint32_t n;
    for (i = 0; i + 9u <= len; ++i) {
        if (mequal(m + i, "SMB 2.002", 9)) two = 1;
        if (mequal(m + i, "SMB 2.???", 9)) wild = 1;
    }
    if (!two && !wild) return 0;
    mzero(rsp, HDR);
    rsp[0] = 0xfe; rsp[1] = 'S'; rsp[2] = 'M'; rsp[3] = 'B'; s16(rsp + 4, 64); s16(rsp + 14, 1); s32(rsp + 16, 1);
    cur->dialect = wild ? 0x02ffu : 0x0202u;
    b = rsp + HDR; mzero(b, 64);
    s16(b, 65); s16(b + 2, 0x01); s16(b + 4, cur->dialect);
    mcopy(b + 8, server_guid, 16);
    s32(b + 28, 65536u); s32(b + 32, 65536u); s32(b + 36, 65536u);
    n = spnego_hint(b + 64);
    s16(b + 56, HDR + 64); s16(b + 58, n);
    return HDR + 64u + n;
}

static uint32_t ntlm_challenge(uint8_t *o, uint32_t client_flags)
{
    uint32_t flags, n, ti, k;
    uint8_t name16[40];
    uint32_t nl = to_u16(name16, cfg_computer, 0);
    uint64_t t;
    flags = 0x00000001u | 0x00000004u | 0x00000200u | 0x00020000u | 0x00080000u | 0x00800000u | 0x00008000u;
    flags |= client_flags & (0x00000010u | 0x20000000u | 0x80000000u | 0x40000000u | 0x02000000u);
    cur->ntlm_flags = flags;
    for (k = 0; k < 8u; k += 4u) s32(cur->chal + k, rnd() ^ (uint32_t)stats[3] ^ ((uint32_t)k << 24));
    mzero(o, 56);
    mcopy(o, "NTLMSSP", 8); s32(o + 8, 2);
    n = (flags & 0x02000000u) ? 56u : 48u;
    s16(o + 12, nl); s16(o + 14, nl); s32(o + 16, n); mcopy(o + n, name16, nl); n += nl;
    s32(o + 20, flags);
    mcopy(o + 24, cur->chal, 8);
    ti = n;
    s16(o + n, 2); s16(o + n + 2, nl); mcopy(o + n + 4, name16, nl); n += 4u + nl;   /* NetBIOS domain */
    s16(o + n, 1); s16(o + n + 2, nl); mcopy(o + n + 4, name16, nl); n += 4u + nl;   /* NetBIOS computer */
    s16(o + n, 4); s16(o + n + 2, nl); mcopy(o + n + 4, name16, nl); n += 4u + nl;   /* DNS domain */
    s16(o + n, 3); s16(o + n + 2, nl); mcopy(o + n + 4, name16, nl); n += 4u + nl;   /* DNS computer */
    t = ft_of_dos(0) + (uint64_t)now() * (10000000u / (hz ? hz : 50u));
    s16(o + n, 7); s16(o + n + 2, 8); s64(o + n + 4, t); n += 12u;                   /* timestamp */
    s32(o + n, 0); n += 4u;                                                          /* EOL */
    s16(o + 40, n - ti); s16(o + 42, n - ti); s32(o + 44, ti);
    if (flags & 0x02000000u) { o[48] = 6; o[49] = 1; s16(o + 50, 7601); o[55] = 15; }
    return n;
}
static int ntlm_authenticate(const uint8_t *m, uint32_t len)
{
    uint32_t ntl = l16(m + 20), nto = l32(m + 24), dl = l16(m + 28), dof = l32(m + 32);
    uint32_t ul = l16(m + 36), uo = l32(m + 40), kl = l16(m + 52), ko = l32(m + 56);
    static uint8_t buf[400];
    uint8_t hash[16], v2[16], proof[16], base[16];
    uint32_t n, i;
    if (len < 64u || nto + ntl > len || dof + dl > len || uo + ul > len || ko + kl > len) return 0;
    if (ntl < 48u || ntl - 16u > 1000u || ul == 0) return 0;
    /* user name must match (case-insensitive) */
    if (!u16_eq_ci(m + uo, ul, cfg_user)) return 0;
    n = to_u16(buf, cfg_pass, 0); smb_md4(buf, n, hash);
    n = to_u16(buf, cfg_user, 1);
    if (n + dl > sizeof buf) return 0;
    mcopy(buf + n, m + dof, dl); n += dl;
    smb_hmac_md5(hash, 16, buf, n, 0, 0, v2);
    smb_hmac_md5(v2, 16, cur->chal, 8, m + nto + 16, ntl - 16u, proof);
    for (i = 0; i < 16u; ++i) if (proof[i] != m[nto + i]) return 0;
    smb_hmac_md5(v2, 16, proof, 16, 0, 0, base);
    if ((cur->ntlm_flags & 0x40000000u) && (l32(m + 60) & 0x40000000u) && kl == 16u)
        smb_rc4(base, 16, m + ko, cur->key, 16);
    else mcopy(cur->key, base, 16);
    return 1;
}
static uint32_t do_session_setup(void)
{
    uint8_t *q = req + HDR, *b;
    uint32_t off = l16(q + 12), len = l16(q + 14), n;
    static uint8_t tok[700];
    const uint8_t *nt;
    if (off < HDR || off + len > req_len) return error_body(ST_INVALID_PARAMETER);
    nt = find_ntlmssp(req + off, len);
    if (!nt) return error_body(ST_LOGON_FAILURE);
    if (l32(nt + 8) == 1) {
        uint32_t k;
        cur->authed = 0; cur->signing = 0;
        s32(cur->session, ++session_counter); s32(cur->session + 4, rnd());
        k = ntlm_challenge(tok, l32(nt + 12));
        cur->ntlm_stage = 1;
        cur->raw_ntlm = (uint8_t)(nt == req + off);           /* raw NTLMSSP, no SPNEGO */
        b = reply(9);
        if (cur->raw_ntlm) { mcopy(b + 8, tok, k); n = k; }
        else n = spnego_resp(b + 8, 1, 1, tok, k);
        s16(b + 4, HDR + 8); s16(b + 6, n);
        mcopy(rsp + 40, cur->session, 8);
        rsp_status = ST_MORE_PROCESSING;
        return 8u + n;
    }
    if (l32(nt + 8) == 3 && cur->ntlm_stage == 1) {
        cur->ntlm_stage = 0;
        if (!mequal(req + 40, cur->session, 8)) return error_body(ST_USER_SESSION_DELETED);
        if (!ntlm_authenticate(nt, (uint32_t)(req + off + len - nt))) {
            stats[2]++;
            mcopy(rsp + 40, cur->session, 8);
            return error_body(ST_LOGON_FAILURE);
        }
        stats[1]++;
        cur->authed = 1; cur->signing = 1;
        b = reply(9);
        n = cur->raw_ntlm ? 0 : spnego_resp(b + 8, 0, 0, 0, 0);
        s16(b + 4, n ? HDR + 8 : 0); s16(b + 6, n);
        mcopy(rsp + 40, cur->session, 8);
        s32(rsp + 16, l32(rsp + 16) | 8u);                     /* final reply is signed: proves the key */
        return 8u + n;
    }
    return error_body(ST_LOGON_FAILURE);
}
#define TID_SHARE 1u
#define TID_IPC 2u
static uint32_t do_tree_connect(void)
{
    uint8_t *q = req + HDR, *b;
    uint32_t off = l16(q + 4), len = l16(q + 6), i, last = 0;
    const uint8_t *p;
    if (off < HDR || off + len > req_len) return error_body(ST_INVALID_PARAMETER);
    p = req + off;
    for (i = 0; i + 1u < len; i += 2u) if (l16(p + i) == '\\') last = i + 2u;
    b = reply(16);
    if (u16_eq_ci(p + last, len - last, "IPC$")) {
        s32(rsp + 36, TID_IPC); b[2] = 2; s32(b + 12, 0x001f01ffu);
        return 16;
    }
    if (!u16_eq_ci(p + last, len - last, cfg_name)) return error_body(ST_BAD_NETWORK_NAME);
    s32(rsp + 36, TID_SHARE);
    b[2] = 1;                                  /* disk */
    s32(b + 4, 0x00000030u);                   /* no offline caching */
    s32(b + 12, cfg_readonly ? 0x001200a9u : 0x001f01ffu);
    return 16;
}
static uint32_t attr_out(const handle_t *h)
{
    uint32_t a = h->attr & 0x27u;
    if (h->is_dir) a |= 0x10u;
    if (cfg_readonly) a |= 0x01u;
    return a ? a : 0x80u;
}
static void put_times(uint8_t *p, uint32_t dt)
{ uint64_t t = ft_of_dos(dt); s64(p, t); s64(p + 8, t); s64(p + 16, t); s64(p + 24, t); }
static uint64_t alloc_size(uint32_t size) { return ((uint64_t)size + 4095u) & ~(uint64_t)4095u; }

static uint32_t do_create(void)
{
    uint8_t *q = req + HDR, *b;
    uint32_t disp = l32(q + 36), opts = l32(q + 40), access = l32(q + 24);
    uint32_t noff = l16(q + 44), nlen = l16(q + 46), st, size = 0, dt = 0, action = 1;
    uint8_t attr = 0;
    static char path[KPATH];
    int r, i, exists, want_write;
    if (l32(req + 36) == TID_IPC) return error_body(ST_OBJECT_NAME_NOT_FOUND);
    if (nlen && (noff < HDR || noff + nlen > req_len)) return error_body(ST_INVALID_PARAMETER);
    st = make_path(path, sizeof path, req + noff, nlen);
    if (st) return error_body(st);
    r = stat_full(path, &size, &attr, &dt);
    if (r == -2) return error_body(ST_OBJECT_PATH_NOT_FOUND);
    exists = r == 0;
    want_write = (access & 0x50010116u) != 0;              /* GENERIC_WRITE/ALL, write, append, delete, attributes */
    if (exists) {
        if ((attr & 0x10) && (opts & 0x40u)) return error_body(ST_FILE_IS_A_DIRECTORY);
        if (!(attr & 0x10) && (opts & 0x01u)) return error_body(ST_NOT_A_DIRECTORY);
        if (disp == 2u) return error_body(ST_OBJECT_NAME_COLLISION);
        if (disp == 0u || disp == 4u || disp == 5u) {           /* replace with an empty file */
            if (attr & 0x10) return error_body(ST_FILE_IS_A_DIRECTORY);
            if (cfg_readonly) return error_body(ST_ACCESS_DENIED);
            r = fs->save(path, "", 0);
            if (r < 0) return error_body(fs_status(r));
            size = 0; action = disp == 0u ? 0u : 3u;
        }
        if (is_root(path) && (opts & 0x1000u)) return error_body(ST_ACCESS_DENIED);
    } else {
        if (disp == 1u || disp == 4u) return error_body(ST_OBJECT_NAME_NOT_FOUND);
        if (cfg_readonly) return error_body(ST_ACCESS_DENIED);
        r = (opts & 0x01u) ? fs->mkdir(path) : fs->create(path);
        if (r < 0) return error_body(fs_status(r));
        attr = (opts & 0x01u) ? 0x10 : 0x20; size = 0; dt = 0; action = 2;
        (void)stat_full(path, &size, &attr, &dt);
    }
    if (cfg_readonly && want_write) return error_body(ST_ACCESS_DENIED);
    for (i = 0; i < (int)HANDLES && handles[i].used; ++i) {}
    if (i == (int)HANDLES) return error_body(ST_INSUFFICIENT_RESOURCES);
    {   handle_t *h = &handles[i];
        mzero(h, sizeof *h);
        h->used = 1; h->conn = (uint8_t)(cur - conns); h->gen = gen_counter++; if (!gen_counter) gen_counter = 1;
        h->is_dir = (attr & 0x10) ? 1 : 0; h->attr = attr; h->size = size; h->dt = dt;
        h->tid = TID_SHARE;
        h->writable = (uint8_t)!cfg_readonly;
        h->delete_on_close = (uint8_t)((opts & 0x1000u) && !cfg_readonly);
        mcopy(h->path, path, slen(path) + 1u);
        related_fid = i;
        b = reply(89);
        b[2] = 0; b[3] = 0; s32(b + 4, action);
        put_times(b + 8, dt);
        s64(b + 40, alloc_size(size)); s64(b + 48, size);
        s32(b + 56, attr_out(h));
        put_fid(b + 64, i);
        return 88;
    }
}
static handle_t *req_handle(const uint8_t *fid, int *index)
{
    if (l32(fid) == 0xffffffffu && l32(fid + 4) == 0xffffffffu && related_fid >= 0) {
        if (index) *index = related_fid;
        return handles[related_fid].used ? &handles[related_fid] : 0;
    }
    return handle_of(cur, fid, index);
}
static uint32_t do_close(void)
{
    uint8_t *q = req + HDR, *b;
    int i;
    handle_t *h = req_handle(q + 8, &i);
    uint32_t st;
    if (!h) return error_body(ST_FILE_CLOSED);
    st = flush_handle(h);
    b = reply(60);
    if (l16(q + 2) & 1u) {
        s16(b + 2, 1);
        put_times(b + 8, h->dt);
        s64(b + 40, alloc_size(h->size)); s64(b + 48, h->size); s32(b + 56, attr_out(h));
    }
    close_handle(i);
    if (st) return error_body(st);
    return 60;
}
static uint32_t do_flush(void)
{
    uint8_t *q = req + HDR;
    handle_t *h = req_handle(q + 8, 0);
    uint32_t st;
    if (!h) return error_body(ST_FILE_CLOSED);
    st = flush_handle(h);
    if (st) return error_body(st);
    reply(4);
    return 4;
}
static uint32_t do_read(void)
{
    uint8_t *q = req + HDR, *b;
    uint32_t want = l32(q + 4), off;
    uint64_t off64 = l64(q + 8);
    handle_t *h = req_handle(q + 16, 0);
    uint32_t got = 0;
    if (!h) return error_body(ST_FILE_CLOSED);
    if (h->is_dir) return error_body(ST_INVALID_DEVICE_REQUEST);
    if (want > 65536u) want = 65536u;
    if (off64 >= h->size) return error_body(ST_END_OF_FILE);
    off = (uint32_t)off64;
    if (want > h->size - off) want = h->size - off;
    b = reply(17);
    b[2] = 0x50;
    if (h->wbuf) { mcopy(b + 16, h->wbuf + off, want); got = want; }
    else while (got < want) {
        int32_t g = fs->read(h->path, off + got, b + 16 + got, want - got);
        if (g <= 0) break;
        got += (uint32_t)g;
    }
    if (!got && want) return error_body(ST_IO_DEVICE_ERROR);
    s32(b + 4, got);
    stats[4] += got;
    return 16u + got;
}
static uint32_t do_write(void)
{
    uint8_t *q = req + HDR, *b;
    uint32_t doff = l16(q + 2), len = l32(q + 4), off;
    uint64_t off64 = l64(q + 8);
    handle_t *h = req_handle(q + 16, 0);
    if (!h) return error_body(ST_FILE_CLOSED);
    if (h->is_dir) return error_body(ST_INVALID_DEVICE_REQUEST);
    if (!h->writable) return error_body(ST_ACCESS_DENIED);
    if (doff < HDR || doff + len > req_len) return error_body(ST_INVALID_PARAMETER);
    if (off64 + len > 32u * 1024u * 1024u) return error_body(ST_DISK_FULL);
    off = (uint32_t)off64;
    if (!ensure_wbuf(h, off + len > h->size ? off + len : h->size)) return error_body(ST_INSUFFICIENT_RESOURCES);
    if (off > h->size) mzero(h->wbuf + h->size, off - h->size);
    mcopy(h->wbuf + off, req + doff, len);
    if (off + len > h->size) h->size = off + len;
    h->dirty = 1;
    b = reply(17);
    s32(b + 4, len);
    return 16;
}
static uint32_t do_ioctl(void)
{
    uint8_t *q = req + HDR, *b;
    uint32_t code = l32(q + 4);
    if (code == 0x00140204u) {                 /* FSCTL_VALIDATE_NEGOTIATE_INFO */
        b = reply(49);
        s32(b + 4, code); mcopy(b + 8, q + 8, 16);
        s32(b + 24, HDR + 48); s32(b + 32, HDR + 48); s32(b + 36, 24);
        s32(b + 48, 0); mcopy(b + 52, server_guid, 16); s16(b + 68, 0x01); s16(b + 70, cur->dialect);
        return 48u + 24u;
    }
    if (code == 0x00060194u) return error_body(ST_FS_DRIVER_REQUIRED);   /* DFS referral */
    if (l32(req + 36) == TID_IPC) return error_body(ST_NOT_SUPPORTED);
    return error_body(ST_INVALID_DEVICE_REQUEST);
}
static uint32_t entry_size(unsigned klass, uint32_t nlen)
{
    switch (klass) {
    case 0x01: return 64u + nlen;
    case 0x02: return 68u + nlen;
    case 0x03: return 94u + nlen;
    case 0x0c: return 12u + nlen;
    case 0x25: return 104u + nlen;
    case 0x26: return 80u + nlen;
    default: return 0;
    }
}
static uint32_t u16_len(const char *s) { return slen(s) * 2u; }
static void put_entry(uint8_t *e, unsigned klass, const char *name, const char *sname, uint32_t size, uint8_t attr, uint32_t dt, uint32_t index)
{
    uint32_t nlen = u16_len(name), a = attr & 0x37u, base = entry_size(klass, 0);
    if (!(a & 0x10u) && !(a & 0x27u)) a = 0x80u;
    if (cfg_readonly) a |= 0x01u;
    s32(e + 4, index);
    if (klass == 0x0c) { s32(e + 8, nlen); to_u16(e + 12, name, 0); return; }
    put_times(e + 8, dt);
    s64(e + 40, size); s64(e + 48, alloc_size(size));
    s32(e + 56, a); s32(e + 60, nlen);
    if (klass == 0x03 || klass == 0x25) {
        uint32_t sl = slen(sname) > 12u ? 24u : u16_len(sname);
        e[68] = (uint8_t)sl; if (sl) to_u16(e + 70, sname, 0);
        if (klass == 0x25) s64(e + 96, (uint64_t)index + 1000u);
    } else if (klass == 0x26) s64(e + 72, (uint64_t)index + 1000u);
    to_u16(e + base, name, 0);
}
static uint32_t do_query_directory(void)
{
    uint8_t *q = req + HDR, *b, *out;
    unsigned klass = q[2], flags = q[3];
    uint32_t noff = l16(q + 24), nlen = l16(q + 26), cap = l32(q + 28), used = 0, last = 0, count = 0;
    int idx;
    handle_t *h = req_handle(q + 8, &idx);
    if (!h) return error_body(ST_FILE_CLOSED);
    if (!h->is_dir) return error_body(ST_INVALID_PARAMETER);
    if (!entry_size(klass, 0)) return error_body(ST_INVALID_INFO_CLASS);
    if (cap > 65536u - 128u) cap = 65536u - 128u;
    if ((flags & 0x11u) || !h->pattern[0]) {
        uint32_t i;
        h->dir_pos = 0; h->any = 0;
        if (nlen && noff >= HDR && noff + nlen <= req_len) {
            for (i = 0; i < nlen / 2u && i < 15u; ++i) h->pattern[i] = (char)l16(req + noff + 2 * i);
            h->pattern[i] = 0;
        } else { h->pattern[0] = '*'; h->pattern[1] = 0; }
    }
    if (dcache_owner != idx || dcache_gen != h->gen || (flags & 0x11u)) {
        if (dcache_fill(h->path) < 0) return error_body(ST_OBJECT_PATH_NOT_FOUND);
        dcache_owner = idx; dcache_gen = h->gen;
    }
    b = reply(9);
    out = b + 8;
    for (;;) {
        const char *name, *sname = ""; uint32_t size = 0, dt = h->dt, es; uint8_t attr = 0x10;
        uint32_t pos = h->dir_pos;
        if (pos >= dcache_count + 2u) break;
        if (pos == 0) name = ".";
        else if (pos == 1) name = "..";
        else { dirent_t *e = &dcache[pos - 2u]; name = dnames + e->noff; sname = e->sname; size = e->size; attr = e->attr; dt = e->dt; }
        if (!wild_match(h->pattern, name) && !(sname[0] && wild_match(h->pattern, sname))) { h->dir_pos++; continue; }
        es = entry_size(klass, u16_len(name));
        es = (es + 7u) & ~7u;
        if (used + es > cap) { if (!count) return error_body(ST_BUFFER_OVERFLOW); break; }
        mzero(out + used, es);
        put_entry(out + used, klass, name, eq_ci(name, sname) ? "" : sname, size, attr, dt, pos);
        if (count) s32(out + last, used - last);
        last = used; used += es; ++count;
        h->dir_pos++;
        if (flags & 0x02u) break;
    }
    if (!count) return error_body(h->any ? ST_NO_MORE_FILES : ST_NO_SUCH_FILE);
    h->any = 1;
    s16(b + 2, HDR + 8); s32(b + 4, used);
    return 8u + used;
}
static uint32_t name_info(uint8_t *o, const handle_t *h)
{
    /* path relative to the share, starting with '\' */
    const char *p = h->path; uint32_t skip = 0, n = 0, i;
    char tmp[64]; const char *r = cfg_path;
    while (*r && skip + 1u < sizeof tmp) tmp[skip++] = upc(*r++);
    while (skip > 3u && tmp[skip - 1] == '\\') --skip;
    if (skip == 3u) skip = 2u;
    for (i = skip; p[i]; ++i) { o[4 + 2 * n] = (uint8_t)p[i]; o[5 + 2 * n] = 0; ++n; }
    if (!n) { o[4] = '\\'; o[5] = 0; n = 1; }
    s32(o, 2u * n);
    return 4u + 2u * n;
}
static uint32_t do_query_info(void)
{
    uint8_t *q = req + HDR, *b, *o;
    unsigned type = q[2], klass = q[3];
    uint32_t cap = l32(q + 4), n = 0;
    handle_t *h = req_handle(q + 24, 0);
    if (!h) return error_body(ST_FILE_CLOSED);
    b = reply(9); o = b + 8;
    mzero(o, 256);
    if (type == 1) {
        switch (klass) {
        case 4: put_times(o, h->dt); s32(o + 32, attr_out(h)); n = 40; break;
        case 5: s64(o, alloc_size(h->size)); s64(o + 8, h->size); s32(o + 16, 1); o[20] = h->delete_on_close; o[21] = h->is_dir; n = 24; break;
        case 6: s64(o, (uint64_t)(h - handles) + 1000u); n = 8; break;
        case 7: n = 4; break;
        case 8: s32(o, cfg_readonly ? 0x001200a9u : 0x001f01ffu); n = 4; break;
        case 14: case 16: case 17: n = (klass == 14) ? 8 : 4; break;
        case 18:
            put_times(o, h->dt); s32(o + 32, attr_out(h));
            s64(o + 40, alloc_size(h->size)); s64(o + 48, h->size); s32(o + 56, 1); o[60] = h->delete_on_close; o[61] = h->is_dir;
            s64(o + 64, (uint64_t)(h - handles) + 1000u);
            s32(o + 76, cfg_readonly ? 0x001200a9u : 0x001f01ffu);
            n = 96u + name_info(o + 96, h);
            break;
        case 21: {                                     /* alternate (short) name */
            uint32_t i, cut = 0; for (i = 0; h->path[i]; ++i) if (h->path[i] == '\\') cut = i + 1;
            n = to_u16(o + 4, h->path + cut, 0); s32(o, n); n += 4; break; }
        case 22:
            if (h->is_dir) n = 0;
            else { s32(o, 0); s32(o + 4, 14); s64(o + 8, h->size); s64(o + 16, alloc_size(h->size)); to_u16(o + 24, "::$DATA", 0); n = 38; }
            break;
        case 34: put_times(o, h->dt); s64(o + 32, alloc_size(h->size)); s64(o + 40, h->size); s32(o + 48, attr_out(h)); n = 56; break;
        case 35: s32(o, attr_out(h)); n = 8; break;
        default: return error_body(ST_NOT_SUPPORTED);
        }
    } else if (type == 2) {
        uint32_t total = 65536u, freec = 32768u, cb = 4096u;
        if (fs->space) (void)fs->space(&total, &freec, &cb);
        if (!cb) cb = 512u;
        switch (klass) {
        case 1: s64(o, ft_of_dos(0)); s32(o + 8, 0x41544f53u); n = to_u16(o + 18, cfg_name, 0); s32(o + 12, n); n += 18; break;
        case 3: s64(o, total); s64(o + 8, freec); s32(o + 16, cb / 512u); s32(o + 20, 512); n = 24; break;
        case 4: s32(o, 7); s32(o + 4, 0x20); n = 8; break;
        case 5: s32(o, 0x00000002u); s32(o + 4, long_ok() ? 255u : 12u); n = to_u16(o + 12, "FAT", 0); s32(o + 8, n); n += 12; break;
        case 7: s64(o, total); s64(o + 8, freec); s64(o + 16, freec); s32(o + 24, cb / 512u); s32(o + 28, 512); n = 32; break;
        case 11: s32(o, 512); s32(o + 4, 512); s32(o + 8, 512); s32(o + 12, 512); n = 28; break;
        default: return error_body(ST_NOT_SUPPORTED);
        }
    } else if (type == 3) {
        /* self-relative descriptor, owner/group Everyone, NULL DACL */
        static const uint8_t sid[12] = {1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0};
        o[0] = 1; s16(o + 2, 0x8004u);
        s32(o + 4, 20); s32(o + 8, 32); mcopy(o + 20, sid, 12); mcopy(o + 32, sid, 12);
        n = 44;
    } else return error_body(ST_NOT_SUPPORTED);
    if (n > cap) {
        if (type == 3) { uint8_t *e = rsp + HDR; mzero(e, 9); s16(e, 9); e[2] = 0; s32(e + 4, 4); s32(e + 8, n); rsp_status = 0xc0000023u; return 12; }
        return error_body(ST_INFO_LENGTH_MISMATCH);
    }
    s16(b + 2, HDR + 8); s32(b + 4, n);
    return 8u + n;
}
static uint32_t do_set_info(void)
{
    uint8_t *q = req + HDR;
    unsigned type = q[2], klass = q[3];
    uint32_t blen = l32(q + 4), boff = l16(q + 8);
    int idx;
    handle_t *h = req_handle(q + 16, &idx);
    const uint8_t *d;
    if (!h) return error_body(ST_FILE_CLOSED);
    if (boff < HDR || boff + blen > req_len) return error_body(ST_INVALID_PARAMETER);
    d = req + boff;
    if (type == 3 || (type == 1 && (klass == 4 || klass == 19 || klass == 14))) { reply(2); return 2; }   /* ignored */
    if (type != 1) return error_body(ST_NOT_SUPPORTED);
    if (cfg_readonly) return error_body(ST_ACCESS_DENIED);
    if (klass == 13 || klass == 64) {                      /* disposition */
        uint32_t del = klass == 13 ? d[0] : (l32(d) & 1u);
        if (del && h->is_dir && !dir_entries_empty(h->path)) return error_body(ST_DIRECTORY_NOT_EMPTY);
        if (del && is_root(h->path)) return error_body(ST_ACCESS_DENIED);
        h->delete_on_close = (uint8_t)(del != 0);
        reply(2); return 2;
    }
    if (klass == 20) {                                     /* end of file */
        uint64_t eof = l64(d);
        if (eof > 32u * 1024u * 1024u) return error_body(ST_DISK_FULL);
        if (h->is_dir) return error_body(ST_INVALID_PARAMETER);
        if ((uint32_t)eof != h->size || !h->wbuf) {
            if (!ensure_wbuf(h, (uint32_t)eof > h->size ? (uint32_t)eof : h->size)) return error_body(ST_INSUFFICIENT_RESOURCES);
            if ((uint32_t)eof > h->size) mzero(h->wbuf + h->size, (uint32_t)eof - h->size);
            h->size = (uint32_t)eof; h->dirty = 1;
        }
        reply(2); return 2;
    }
    if (klass == 10) {                                     /* rename */
        static char to[KPATH]; uint32_t st, nlen = l32(d + 16), tsz; uint8_t tattr; uint32_t tdt; int r;
        if (20u + nlen > blen) return error_body(ST_INVALID_PARAMETER);
        st = make_path(to, sizeof to, d + 20, nlen);
        if (st) return error_body(st);
        st = flush_handle(h); if (st) return error_body(st);
        if (stat_full(to, &tsz, &tattr, &tdt) == 0) {
            if (!d[0] || (tattr & 0x10)) return error_body(ST_OBJECT_NAME_COLLISION);
            r = fs->remove(to); if (r < 0) return error_body(fs_status(r));
        }
        r = fs->move(h->path, to);
        if (r < 0) return error_body(fs_status(r));
        mcopy(h->path, to, slen(to) + 1u);
        if (dcache_owner >= 0) dcache_owner = -1;
        reply(2); return 2;
    }
    return error_body(ST_NOT_SUPPORTED);
}

/* --- request dispatch ---------------------------------------------------------------- */
static void sign(uint8_t *h, uint32_t len)
{
    uint8_t mac[32];
    s32(h + 16, l32(h + 16) | 0x00000008u);
    mzero(h + 48, 16);
    smb_hmac_sha256(cur->key, h, len, mac);
    mcopy(h + 48, mac, 16);
}
static int verify(uint8_t *h, uint32_t len)
{
    uint8_t mac[32], got[16];
    mcopy(got, h + 48, 16); mzero(h + 48, 16);
    smb_hmac_sha256(cur->key, h, len, mac);
    mcopy(h + 48, got, 16);
    return mequal(mac, got, 16);
}
static uint32_t handle_one(void)
{
    unsigned cmd = l16(req + 12);
    rsp_status = ST_OK;
    stats[3]++;
    if (cmd != 0 && cmd != 1 && cmd != 13) {
        if (!cur->authed || !mequal(req + 40, cur->session, 8)) return error_body(ST_USER_SESSION_DELETED);
        if (cmd != 3 && cmd != 2 && l32(req + 36) != TID_SHARE && l32(req + 36) != TID_IPC) return error_body(ST_NETWORK_NAME_DELETED);
    }
    switch (cmd) {
    case 0: return do_negotiate();
    case 1: return do_session_setup();
    case 2: cur->ntlm_stage = 9; reply(4); return 4;      /* LOGOFF: session ends after the (signed) reply */
    case 3: return do_tree_connect();
    case 4: { uint32_t i; for (i = 0; i < HANDLES; ++i) if (handles[i].used && &conns[handles[i].conn] == cur) close_handle((int)i); reply(4); return 4; }
    case 5: return do_create();
    case 6: return do_close();
    case 7: return do_flush();
    case 8: return do_read();
    case 9: return do_write();
    case 10: reply(4); return 4;                            /* LOCK: granted */
    case 11: return do_ioctl();
    case 13: reply(4); return 4;                            /* ECHO */
    case 14: return do_query_directory();
    case 15: return error_body(ST_NOT_SUPPORTED);           /* CHANGE_NOTIFY */
    case 16: return do_query_info();
    case 17: return do_set_info();
    case 18: reply(24); return 24;
    default: return error_body(ST_NOT_SUPPORTED);
    }
}
/* one NetBIOS frame in c->rx[4..4+len) -> reply in c->tx; returns reply bytes */
static uint32_t process(conn_t *c, uint32_t len)
{
    uint8_t *m = c->rx + 4;
    uint32_t off = 0, out = 4, prev_rsp = 0;
    cur = c;
    related_fid = -1;
    if (len >= 4u && m[0] == 0xff && m[1] == 'S' && m[2] == 'M' && m[3] == 'B' && m[4] == 0x72) {
        uint32_t n;
        rsp = c->tx + 4;
        n = do_smb1_negotiate(m, len);
        return n ? 4u + n : 0;
    }
    for (;;) {
        uint32_t next, body, total;
        uint8_t *rh;
        if (off + HDR > len) return 0;
        req = m + off;
        if (req[0] != 0xfe || req[1] != 'S' || req[2] != 'M' || req[3] != 'B') return 0;
        next = l32(req + 20);
        req_len = next ? next : len - off;
        if (next && (next < HDR || off + next > len)) return 0;
        if (cur->signing && (l32(req + 16) & 8u) && !verify(req, req_len)) return 0;   /* forged: drop */
        if (!(l32(req + 16) & 4u)) related_fid = -1;
        rh = c->tx + out;
        if (out + HDR + 65536u + 256u > IOBUF) return 0;
        rsp = rh;
        mzero(rh, HDR);
        rh[0] = 0xfe; rh[1] = 'S'; rh[2] = 'M'; rh[3] = 'B';
        s16(rh + 4, 64);
        s16(rh + 6, l16(req + 6));                          /* credit charge */
        s16(rh + 12, l16(req + 12));
        { uint32_t cr = l16(req + 14); if (cr < 1u) cr = 1u; if (cr > 64u) cr = 64u; s16(rh + 14, cr); }
        s32(rh + 16, 0x00000001u | (l32(req + 16) & 0x00000004u) | (l32(req + 16) & 0x00000008u));
        mcopy(rh + 24, req + 24, 8);                        /* MessageId */
        mcopy(rh + 32, req + 32, 4);
        mcopy(rh + 36, req + 36, 4);                        /* TreeId */
        mcopy(rh + 40, req + 40, 8);                        /* SessionId */
        body = handle_one();
        s32(rh + 8, rsp_status);
        total = HDR + body;
        if (next) { while (total & 7u) rh[total++] = 0; }
        if (prev_rsp) s32(c->tx + prev_rsp + 20, out - prev_rsp);
        prev_rsp = out;
        out += total;
        if (!next) break;
        off += next;
    }
    /* sign the replies to signed requests (after NextCommand is final) */
    {   uint32_t p = 4;
        for (;;) {
            uint32_t nx = l32(c->tx + p + 20), seg = nx ? nx : out - p;
            if (l32(c->tx + p + 16) & 8u) {
                if (cur->signing && cur->authed) sign(c->tx + p, seg);
                else s32(c->tx + p + 16, l32(c->tx + p + 16) & ~8u);
            }
            if (!nx) break;
            p += nx;
        }
    }
    if (cur->ntlm_stage == 9) { cur->authed = 0; cur->signing = 0; cur->ntlm_stage = 0; }
    return out;
}

/* --- network ----------------------------------------------------------------------------- */
static void drop(conn_t *c)
{
    uint32_t i;
    for (i = 0; i < HANDLES; ++i) if (handles[i].used && &conns[handles[i].conn] == c) close_handle((int)i);
    if (c->sock) net->tcp_close(c->sock);
    c->sock = 0; c->rx_len = 0; c->authed = 0; c->signing = 0; c->ntlm_stage = 0;
}
static int send_all(conn_t *c, const uint8_t *p, uint32_t n)
{
    uint32_t t0 = now();
    while (n) {
        int32_t r = net->tcp_send(c->sock, p, n);
        if (r < 0) return 0;
        if (r) { p += r; n -= (uint32_t)r; t0 = now(); }
        else { net->poll(); if (now() - t0 > 20u * hz) return 0; }
    }
    return 1;
}
static void serve(conn_t *c)
{
    for (;;) {
        int32_t r;
        uint32_t want;
        if (c->rx_len < 4u) want = 4u - c->rx_len;
        else {
            uint32_t len = (uint32_t)c->rx[1] << 16 | (uint32_t)c->rx[2] << 8 | c->rx[3];
            if (c->rx[0] != 0 || len > IOBUF - 8u) { drop(c); return; }
            if (c->rx_len == 4u + len) {
                uint32_t n = len ? process(c, len) : 0;
                c->rx_len = 0;
                if (len && !n) { drop(c); return; }
                if (n) {
                    uint32_t body = n - 4u;
                    c->tx[0] = 0; c->tx[1] = (uint8_t)(body >> 16); c->tx[2] = (uint8_t)(body >> 8); c->tx[3] = (uint8_t)body;
                    if (!send_all(c, c->tx, n)) { drop(c); return; }
                }
                c->last_io = now();
                continue;
            }
            want = 4u + len - c->rx_len;
        }
        r = net->tcp_recv(c->sock, c->rx + c->rx_len, want);
        if (r < 0) { drop(c); return; }
        if (!r) {
            /* half a request: keep collecting, but not forever */
            if (c->rx_len && now() - c->last_io > 30u * hz) drop(c);
            return;
        }
        c->rx_len += (uint32_t)r; c->last_io = now();
    }
}
static void smbd_poll(void)
{
    uint32_t i;
    if (!cfg_enable || listener <= 0) return;
    for (;;) {
        int h = net->tcp_accept(listener);
        if (h <= 0) break;
        for (i = 0; i < SMBD_CONNS && conns[i].sock; ++i) {}
        if (i == SMBD_CONNS) { net->tcp_close(h); continue; }
        mzero(&conns[i].rx_len, sizeof(conn_t) - (uint32_t)((uint8_t *)&conns[i].rx_len - (uint8_t *)&conns[i]));
        conns[i].sock = h; conns[i].last_io = now();
        stats[0]++;
    }
    for (i = 0; i < SMBD_CONNS; ++i) if (conns[i].sock) serve(&conns[i]);
}
static int smbd_reload(void)
{
    uint32_t i;
    for (i = 0; i < SMBD_CONNS; ++i) if (conns[i].sock) drop(&conns[i]);
    if (listener > 0) { net->tcp_close(listener); listener = 0; }
    if (!load_config()) return 0;
    listener = net->tcp_listen(cfg_port);
    return listener > 0;
}
static int smbd_status(char *text, uint32_t cap)
{
    uint32_t n = 0, i, k = 0;
    const char *parts[6];
    for (i = 0; i < SMBD_CONNS; ++i) if (conns[i].sock && conns[i].authed) ++k;
    parts[0] = "\\\\"; parts[1] = cfg_computer; parts[2] = "\\"; parts[3] = cfg_name; parts[4] = " = "; parts[5] = cfg_path;
    if (!text || !cap) return (int)k;
    for (i = 0; i < 6u; ++i) { uint32_t j; for (j = 0; parts[i][j] && n + 1u < cap; ++j) text[n++] = parts[i][j]; }
    text[n] = 0;
    return (int)k;
}

int smbd_module_main(const kernel_module_api_t *api)
{
    uint32_t i;
    if (!api || api->magic != KERNEL_MODULE_API_MAGIC || !api->register_service || !api->find_service || !api->alloc || !api->free)
        return 0;
    kapi = api;
    timer = (const kernel_timer_service_t *)api->find_service(KERNEL_SERVICE_TIMER, KERNEL_TIMER_VERSION);
    net = (const kernel_net_service_t *)api->find_service(KERNEL_SERVICE_NET, KERNEL_NET_VERSION);
    fs = (const kernel_files_service_t *)api->find_service(KERNEL_SERVICE_FILES, KERNEL_FILES_VERSION);
    if (!timer || !timer->ticks || !net || net->magic != KERNEL_NET_MAGIC || net->size < sizeof(*net) || !net->tcp_listen) return 0;
    if (!fs || fs->magic != KERNEL_FILES_MAGIC) return 0;
    if (timer->frequency_hz) hz = timer->frequency_hz;
    for (i = 0; i < SMBD_CONNS; ++i) {
        conns[i].rx = (uint8_t *)api->alloc(IOBUF, 16u, 0x010du, 3u, 1);
        conns[i].tx = (uint8_t *)api->alloc(IOBUF, 16u, 0x010du, 3u, 1);
        if (!conns[i].rx || !conns[i].tx) return 0;
    }
    dcache = (dirent_t *)api->alloc(DIR_MAX * sizeof(dirent_t), 16u, 0x010du, 3u, 1);
    dnames = (char *)api->alloc(NAMES_BYTES, 16u, 0x010du, 3u, 1);
    handles = (handle_t *)api->alloc(HANDLES * sizeof(handle_t), 16u, 0x010du, 3u, 1);
    if (!dcache || !dnames || !handles) return 0;
    mzero(handles, HANDLES * sizeof(handle_t));
    for (i = 0; i < 16u; i += 4u) s32(server_guid + i, rnd() ^ 0x41544f53u);
    (void)smbd_reload();
    svc.magic = SMBD_MAGIC;
    svc.version = 1;
    svc.size = (uint16_t)sizeof(svc);
    svc.poll = smbd_poll;
    svc.reload = smbd_reload;
    svc.stats = stats;
    svc.status = smbd_status;
    return api->register_service(KERNEL_SERVICE_SMBD, 1, &svc);
}
