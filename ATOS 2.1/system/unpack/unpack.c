/* UNPACK.APP - unpack an archive into a folder (ATOS).
 *
 * The desktop starts it with the archive's full path when an archive is
 * double-clicked in a file window.  It shows what is inside and asks where
 * to put it: UNPACK (into the folder in the field - by default a new folder
 * named after the archive), HERE (next to the archive) or CANCEL.  Long or
 * odd names are mapped to 8.3, consistently for a whole folder; a name that
 * would collide gets ~1..~9.  Files that already exist are only replaced
 * after a question.
 *
 * Formats: ZIP (stored/deflate), GZIP, TAR, TGZ, LZH/LHA (-lh0- -lh1-
 * -lh4..7-), ARC (stored, packed, squeezed, crunched, squashed), ZOO
 * (LZW, lh5), MSA and .ST floppy images.  RAR is UNRAR.APP (same UI,
 * compiled with UP_RAR_ONLY).
 */
#include "app_abi.h"
#include "gui_app.h"
#include "up.h"

#define KKEY 0x4b4b4559u
#define KMOU 0x4b4d4f55u
#define WCLS 0x57434c53u
#define WMOV 0x574d4f56u
#define FREF 0x46524546u
#define WW 448u
#define WH 176u
#define LIST_MAX 48u
#define LINES 6u
#define FIELD_Y 112
#define BTN_Y 142
#define BTN_W 96

static int32_t gfx_pid;
static uint32_t my_pid;
static gui_draw_t *list;
static unsigned n, quit, dirty = 1, prev_left;
static int wx = 160, wy = 120;
static gui_message_t pending[16];
static unsigned head, tail;
static char line[LINES][58];
static char title[24];
static uint32_t t_start;

static char arcpath[64], arcdir[64], arcbase[13], field[64];
static unsigned field_len, field_on;
static const char *btn[3];                 /* left to right, 0 = none */
static void (*btn_fn[3])(void);
static int type;
static char quick;                        /* 'T', 'H' or 0 = ask */
static uint8_t *arc; static uint32_t arc_size;

/* ---- arena allocator: ONE kernel block (a process may hold only eight) ------- */
typedef struct blk { uint32_t size; uint32_t used; } blk_t;   /* size incl. header */
static uint8_t *arena; static uint32_t arena_size;
#ifndef UP_RAR_ONLY
/* gcc may emit memset for local arrays; UNRAR.APP gets it from mini_libc.c */
void *memset(void *d, int c, unsigned long n);
void *memset(void *d, int c, unsigned long n) { up_memset(d, c, (uint32_t)n); return d; }
#endif
void *up_alloc(uint32_t want)
{
    uint32_t p = 0, need = ((want + 15u) & ~7u) + 8u;
    while (p + sizeof(blk_t) <= arena_size) {
        blk_t *b = (blk_t *)(void *)(arena + p);
        if (!b->size) return 0;
        if (!b->used) {
            /* merge following free blocks first */
            while (p + b->size < arena_size) {
                blk_t *nb = (blk_t *)(void *)(arena + p + b->size);
                if (nb->used || !nb->size) break;
                b->size += nb->size;
            }
            if (b->size >= need) {
                if (b->size - need >= 64u) {
                    blk_t *r = (blk_t *)(void *)(arena + p + need);
                    r->size = b->size - need; r->used = 0; b->size = need;
                }
                b->used = 1;
                return (void *)(b + 1);
            }
        }
        p += b->size;
    }
    return 0;
}
void up_free(void *ptr)
{
    if (ptr) ((blk_t *)ptr)[-1].used = 0;
}
void *up_realloc(void *ptr, uint32_t want)
{
    uint32_t have; void *q;
    if (!ptr) return up_alloc(want);
    have = ((blk_t *)ptr)[-1].size - sizeof(blk_t);
    if (want <= have) return ptr;
    q = up_alloc(want);
    if (!q) return 0;
    up_memcpy(q, ptr, have);
    up_free(ptr);
    return q;
}
static int arena_init(void)
{
    uint32_t want = 16u * 1024u * 1024u - 4096u;
    while (want >= 128u * 1024u) {
        int32_t r = gui_call(ATOS_CALL_ALLOC, want, 1, 0, 0);
        if (r > 0) { arena = (uint8_t *)(uintptr_t)(uint32_t)r; arena_size = want & ~7u; break; }
        want = want / 4u * 3u;
    }
    if (!arena) {
        int32_t r = gui_call(ATOS_CALL_ALLOC, 960u * 1024u, 0, 0, 0);
        if (r <= 0) return 0;
        arena = (uint8_t *)(uintptr_t)(uint32_t)r; arena_size = 960u * 1024u;
    }
    ((blk_t *)(void *)arena)->size = arena_size; ((blk_t *)(void *)arena)->used = 0;
    return 1;
}

/* ---- small helpers -------------------------------------------------------------- */
static unsigned slen(const char *s) { unsigned k = 0; while (s && s[k]) ++k; return k; }
static void scat(char *d, const char *s, unsigned cap) { unsigned k = slen(d); while (*s && k + 1u < cap) d[k++] = *s++; d[k] = 0; }
static void say(unsigned i, const char *a, const char *b)
{
    if (i < LINES) { line[i][0] = 0; scat(line[i], a, sizeof line[i]); if (b) scat(line[i], b, sizeof line[i]); }
    dirty = 1;
}
static void unum(char *s, uint32_t v) { number(s, v); }
static void kb(char *s, uint32_t bytes)
{
    char v[12];
    if (bytes < 10240u) { unum(v, bytes); s[0] = 0; scat(s, v, 16); scat(s, " BYTES", 16); }
    else { unum(v, (bytes + 512u) / 1024u); s[0] = 0; scat(s, v, 16); scat(s, " KB", 16); }
}
static void desktop_refresh(void)
{
    int32_t pid = lookup("SYSTEM.DESK");
    if (pid > 0) (void)send((uint32_t)pid, FREF, 0, 0, 0);
}

/* ---- window / IPC (same contract as FILEOPS) ------------------------------------- */
static void copy_message(gui_message_t *d, const gui_message_t *s)
{ unsigned i; for (i = 0; i < sizeof(*d); ++i) ((volatile uint8_t *)d)[i] = ((const uint8_t *)s)[i]; }
static int pop(gui_message_t *m) { if (head == tail) return 0; copy_message(m, &pending[head++ % 16u]); return 1; }
static int32_t gfx(uint32_t op, uint32_t a, uint32_t b, uint32_t c)
{
    gui_message_t m;
    if (send((uint32_t)gfx_pid, op, a, b, c)) return -1;
    for (;;) {
        if (receive(&m, 1)) return -1;
        if (m.sender == (uint32_t)gfx_pid) return (int32_t)m.v[1];
        if (tail - head < 16u) copy_message(&pending[tail++ % 16u], &m);
    }
}
static void add(uint16_t kind, int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t color, const char *text)
{
    gui_draw_t *d; uint8_t *p; unsigned i;
    if (n >= LIST_MAX) return;
    d = &list[n++]; p = (uint8_t *)d;
    for (i = 0; i < sizeof(*d); i++) p[i] = 0;
    d->kind = kind; d->x = x; d->y = y; d->w = w; d->h = h; d->color = color; d->background = 1;
    if (text) copytext(d->text, text, sizeof(d->text));
}
static int btn_x(unsigned i) { return (int)WW - 12 - (int)(3u - i) * (BTN_W + 8); }
static void paint(void)
{
    unsigned i;
    n = 0;
    add(GUI_FILL, 0, 0, WW, WH, 1, 0);
    for (i = 0; i < LINES; ++i) if (line[i][0]) {     /* a draw item holds 31 characters */
        add(GUI_TEXT, 12, (int16_t)(6 + i * 17), 0, 0, 0, line[i]);
        if (slen(line[i]) > 31u) add(GUI_TEXT, 12 + 31 * 8, (int16_t)(6 + i * 17), 0, 0, 0, line[i] + 31);
    }
    if (field_on) {
        char t[64]; unsigned l = field_len, off = l > 51u ? l - 51u : 0;
        add(GUI_FILL, 12, FIELD_Y, (uint16_t)(WW - 24), 20, 1, 0);
        add(GUI_BEVEL, 12, FIELD_Y, (uint16_t)(WW - 24), 20, 0, 0);
        list[n - 1u].reserved = 1;
        t[0] = 0; scat(t, field + off, sizeof t); scat(t, "_", sizeof t);
        add(GUI_TEXT, 16, FIELD_Y + 2, 0, 0, 0, t);
        if (slen(t) > 31u) add(GUI_TEXT, 16 + 31 * 8, FIELD_Y + 2, 0, 0, 0, t + 31);
    }
    for (i = 0; i < 3u; ++i) if (btn[i]) {
        int x = btn_x(i); unsigned l = slen(btn[i]);
        add(GUI_FILL, (int16_t)x, BTN_Y, BTN_W, 24, 1, 0);
        add(GUI_BEVEL, (int16_t)x, BTN_Y, BTN_W, 24, 0, 0);
        add(GUI_TEXT, (int16_t)(x + (BTN_W - (int)l * 8) / 2), BTN_Y + 4, 0, 0, 0, btn[i]);
    }
    (void)gfx(18, (uint32_t)(uintptr_t)list, (uint32_t)n, 0);
    dirty = 0;
}
static void buttons(const char *a, void (*fa)(void), const char *b, void (*fb)(void), const char *c, void (*fc)(void))
{ btn[0] = a; btn_fn[0] = fa; btn[1] = b; btn_fn[1] = fb; btn[2] = c; btn_fn[2] = fc; dirty = 1; }
static void cancel(void) { quit = 1; }
static void event(const gui_message_t *m);
static void pump(void)
{
    gui_message_t m; unsigned budget = 0;
    while (budget++ < 16u && (pop(&m) || receive(&m, 0) == 0)) event(&m);
}
static uint32_t poll_t;
void up_poll(void)
{
    uint32_t t = hires();
    if ((uint32_t)(t - poll_t) < 2000u) return;     /* ~0.16 s */
    poll_t = t;
    pump();
}

/* ---- 8.3 names ------------------------------------------------------------------- */
#define MAP_MAX 1024u
typedef struct { uint16_t parent; uint32_t hash; char n83[13]; uint8_t isdir; } map_t;
static map_t *maps; static unsigned map_count;
static uint32_t hash_of(const char *s, unsigned len)
{ uint32_t h = 2166136261u; while (len--) { h ^= (uint8_t)*s++; h *= 16777619u; } return h; }
static int ok83(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '!' || c == '#' ||
           c == '$' || c == '%' || c == '&' || c == '(' || c == ')' || c == '@' || c == '^' || c == '{' || c == '}' || c == '~';
}
static void make83(char *out, const char *s, unsigned len)
{
    unsigned i, o = 0, dot = len, e = 0, b = 0; char base[9], ext[4];
    for (i = 0; i < len; ++i) if (s[i] == '.') dot = i;
    for (i = 0; i < dot && b < 8u; ++i) {
        char c = s[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c == ' ' || c == '.') continue;
        base[b++] = ok83(c) ? c : '_';
    }
    for (i = dot + 1u; i < len && e < 3u; ++i) {
        char c = s[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c == ' ') continue;
        ext[e++] = ok83(c) ? c : '_';
    }
    if (!b) base[b++] = '_';
    for (i = 0; i < b; ++i) out[o++] = base[i];
    if (e) { out[o++] = '.'; for (i = 0; i < e; ++i) out[o++] = ext[i]; }
    out[o] = 0;
}
static int same(const char *a, const char *b) { while (*a && *a == *b) { ++a; ++b; } return *a == *b; }
static int sibling_has(unsigned parent, const char *n83)
{
    unsigned i;
    for (i = 1; i < map_count; ++i) if (maps[i].parent == parent && same(maps[i].n83, n83)) return 1;
    return 0;
}
/* one path component -> map index (creating it) */
static int map_comp(unsigned parent, const char *s, unsigned len, int isdir, int *created)
{
    uint32_t h = hash_of(s, len); unsigned i;
    *created = 0;
    for (i = 1; i < map_count; ++i) if (maps[i].parent == parent && maps[i].hash == h && maps[i].isdir == (uint8_t)isdir) return (int)i;
    if (map_count >= MAP_MAX) return -1;
    {
        map_t *m = &maps[map_count]; char t[13];
        make83(t, s, len);
        if (sibling_has(parent, t)) {             /* NAME~1 .. NAME~9 */
            unsigned k, b = 0, dot = 0; char base[9], ext[5];
            for (k = 0; t[k] && t[k] != '.'; ++k) base[b++] = t[k];
            base[b] = 0;
            ext[0] = 0; if (t[k] == '.') { for (dot = 0; t[k] && dot < 4u; ++k) ext[dot++] = t[k]; ext[dot] = 0; }
            if (b > 6u) b = 6u;
            for (k = 1; k <= 9u; ++k) {
                unsigned o = 0, j;
                for (j = 0; j < b; ++j) t[o++] = base[j];
                t[o++] = '~'; t[o++] = (char)('0' + k);
                for (j = 0; ext[j]; ++j) t[o++] = ext[j];
                t[o] = 0;
                if (!sibling_has(parent, t)) break;
            }
            if (k > 9u) return -1;
        }
        m->parent = (uint16_t)parent; m->hash = h; m->isdir = (uint8_t)isdir;
        for (i = 0; i < 13u; ++i) { m->n83[i] = t[i]; if (!t[i]) break; }
        *created = 1;
        return (int)map_count++;
    }
}

/* ---- the sink ------------------------------------------------------------------- */
enum { PASS_LIST, PASS_CHECK, PASS_WRITE };
static int pass;
static uint32_t c_files, c_dirs, c_bytes, c_skip, c_exist, c_long, c_done, c_fail, c_replaced, c_total;
static int replace_ok;
static uint32_t t_work;
static char top[64]; static int top_state;        /* 0 none yet, 1 one folder, 2 mixed */
static char last_name[40];
static int32_t stat_of(const char *p, uint32_t *size, uint32_t *attr)
{
    uint32_t st[2]; int32_t r = gui_call(ATOS_CALL_STAT, 0, 0, (void *)p, st);
    if (r >= 0) { if (size) *size = st[0]; if (attr) *attr = st[1]; }
    return r;
}
/* archive path -> destination path; mkdir: create the folders on the way */
static int dest_of(const char *path, int isdir, char *out, int mkdir)
{
    unsigned parent = 0, o, s = 0, i;
    out[0] = 0; scat(out, field, 64);
    o = slen(out);
    for (i = 0;; ++i) {
        if (path[i] == '/' || !path[i]) {
            int last = !path[i], created, idx;
            if (i > s) {
                unsigned k;
                idx = map_comp(parent, path + s, i - s, last ? isdir : 1, &created);
                if (idx < 0) return -1;
                if (o && out[o - 1] != '\\') { if (o + 1u >= 64u) return -1; out[o++] = '\\'; }
                for (k = 0; maps[idx].n83[k]; ++k) { if (o + 1u >= 64u) return -1; out[o++] = maps[idx].n83[k]; }
                out[o] = 0;
                if (mkdir && created && (!last || isdir)) (void)gui_call(ATOS_CALL_MKDIR, 0, 0, out, 0);
                parent = (unsigned)idx;
            }
            if (last) break;
            s = i + 1u;
        }
    }
    return 0;
}
static void note_top(const char *path, int isdir)
{
    unsigned k = 0;
    while (path[k] && path[k] != '/') ++k;
    if (!path[k] && !isdir) { top_state = 2; return; }    /* a file at the top */
    if (top_state == 0) { unsigned j; for (j = 0; j < k && j < 63u; ++j) top[j] = path[j]; top[j] = 0; top_state = 1; return; }
    if (top_state == 1) { unsigned j; for (j = 0; j < k; ++j) if (top[j] != path[j]) break; if (j != k || top[k]) top_state = 2; }
}
static void show_progress(const char *path)
{
    char v[12], b[58]; unsigned l = slen(path);
    unum(v, c_done + c_fail + 1u); b[0] = 0; scat(b, "UNPACKING ", sizeof b); scat(b, v, sizeof b);
    scat(b, " / ", sizeof b); unum(v, c_total); scat(b, v, sizeof b);
    say(2, b, 0);
    say(3, l > 52u ? path + l - 52u : path, 0);
    paint(); pump();
}
static int begun;
static void s_begin(up_sink_t *s, const char *path, uint32_t size)
{
    (void)s; (void)size;
    if (pass == PASS_WRITE) { show_progress(path); begun = 1; }
}
static int s_file(up_sink_t *s, const char *path, const uint8_t *data, uint32_t size)
{
    char dst[64];
    (void)s;
    if (quit) return -1;
    if (pass == PASS_LIST) { ++c_files; c_bytes += size; note_top(path, 0); return 0; }
    if (dest_of(path, 0, dst, pass == PASS_WRITE) < 0) { ++c_long; if (pass == PASS_WRITE) ++c_fail; return 0; }
    if (pass == PASS_CHECK) { if (stat_of(dst, 0, 0) >= 0) ++c_exist; return 0; }
    {
        uint32_t attr = 0; int exists = stat_of(dst, 0, &attr) >= 0; int32_t r;
        if (exists && (!replace_ok || (attr & 0x10u))) { ++c_skip; begun = 0; return 0; }
        if (!begun) show_progress(path);
        begun = 0;
        r = gui_call(ATOS_CALL_SAVE, size, 0, dst, (void *)data);
        if (r < 0) ++c_fail; else { ++c_done; if (exists) ++c_replaced; }
        {   unsigned l = slen(path), k; const char *b = l > 38u ? path + l - 38u : path;
            for (k = 0; b[k] && k < 39u; ++k) last_name[k] = b[k];
            last_name[k] = 0; }
    }
    return quit ? -1 : 0;
}
static int s_dir(up_sink_t *s, const char *path)
{
    char dst[64];
    (void)s;
    if (pass == PASS_LIST) { ++c_dirs; note_top(path, 1); return 0; }
    if (dest_of(path, 1, dst, pass == PASS_WRITE) < 0) ++c_long;
    return quit ? -1 : 0;
}
static void s_skip(up_sink_t *s, const char *path, int why)
{
    (void)s; (void)path; (void)why;
    if (pass != PASS_CHECK) ++c_skip;
}
/* filled in run_pass(): an initialised function-pointer table would hold
   link-time addresses, and a -mpcrel application is not relocated */
static up_sink_t sink;

static int run_pass(int p)
{
    int r;
    pass = p; map_count = 1; sink.listing = p != PASS_WRITE;
    sink.file = s_file; sink.dir = s_dir; sink.skip = s_skip; sink.begin = s_begin;
    r = up_run(type, arc, arc_size, arcpath, &sink);
    return r;
}

/* ---- dialog states ----------------------------------------------------------------- */
static void finish(void);
static void do_write(void)
{
    field_on = 0;
    buttons(0, 0, 0, 0, "STOP", cancel);
    title[0] = 0; scat(title, "UNPACKING", sizeof title);
    (void)gfx(21, (uint32_t)(uintptr_t)title, 0, 0);
    say(1, "TO: ", field);
    (void)gui_call(ATOS_CALL_MKDIR, 0, 0, field, 0);
    say(4, "", 0);
    c_done = c_fail = c_skip = c_replaced = c_long = 0;
    t_work = hires();
    (void)run_pass(PASS_WRITE);
    finish();
}
static void do_replace(void) { replace_ok = 1; do_write(); }
static void do_keep(void) { replace_ok = 0; do_write(); }
static void start_check(void)
{
    char v[12], b[58];
    while (field_len > 3u && field[field_len - 1u] == '\\') field[--field_len] = 0;
    if (!field_len) return;
    c_exist = c_long = 0;
    say(2, "CHECKING THE TARGET...", 0); paint();
    (void)run_pass(PASS_CHECK);
    if (c_exist) {
        unum(v, c_exist); b[0] = 0; scat(b, v, sizeof b); scat(b, c_exist == 1u ? " FILE ALREADY EXISTS THERE." : " FILES ALREADY EXIST THERE.", sizeof b);
        say(2, b, 0); say(3, "REPLACE THEM?", 0); say(4, "", 0);
        field_on = 0;
        buttons("REPLACE", do_replace, "KEEP OLD", do_keep, "CANCEL", cancel);
        return;
    }
    replace_ok = 1;
    do_write();
}
static void here(void)
{
    copytext(field, arcdir, sizeof field); field_len = slen(field);
    start_check();
}
static void finish(void)
{
    char v[12], b[58];
    if (quit) { quit = 0; say(0, "STOPPED.", 0); }
    else say(0, c_fail ? "DONE, WITH ERRORS." : "DONE.", 0);
    unum(v, c_done); b[0] = 0; scat(b, v, sizeof b); scat(b, c_done == 1u ? " FILE UNPACKED" : " FILES UNPACKED", sizeof b);
    if (c_replaced) { scat(b, ", ", sizeof b); unum(v, c_replaced); scat(b, v, sizeof b); scat(b, " REPLACED", sizeof b); }
    say(1, b, 0);
    say(2, "TO: ", field);
    {   uint32_t secs = (uint32_t)(hires() - t_work) / 12288u;
        unum(v, secs); b[0] = 0; scat(b, "TIME: ", sizeof b); scat(b, v, sizeof b); scat(b, " S", sizeof b);
        say(5, b, 0); }
    b[0] = 0;
    if (c_skip) { unum(v, c_skip); scat(b, v, sizeof b); scat(b, " SKIPPED (OLD KEPT/METHOD/CRC)", sizeof b); }
    say(3, b, 0);
    b[0] = 0;
    if (c_fail) { unum(v, c_fail); scat(b, v, sizeof b); scat(b, " FAILED (DISK FULL OR PATH TOO LONG)", sizeof b); }
    say(4, b, 0);
    title[0] = 0; scat(title, "UNPACK", sizeof title);
    (void)gfx(21, (uint32_t)(uintptr_t)title, 0, 0);
    buttons(0, 0, 0, 0, "CLOSE", cancel);
    desktop_refresh();
}

/* ---- input ------------------------------------------------------------------------ */
static void event(const gui_message_t *m)
{
    if (m->sender) return;
    if (m->v[0] == WCLS) { quit = 1; return; }
    if (m->v[0] == WMOV) { wx = (int16_t)(m->v[1] >> 16); wy = (int16_t)m->v[1]; return; }
    if (m->v[0] == KKEY && ((m->v[1] >> 24) & 255u) == 1u) {
        unsigned scan = m->v[1] & 127u, ch = m->v[2] & 255u;
        if ((uint32_t)(hires() - t_start) < 4915u) return;
        if (scan == 1u) { quit = 1; return; }
        if (scan == 0x1cu || ch == 13u) { unsigned i; for (i = 0; i < 3u; ++i) if (btn[i]) { btn_fn[i](); return; } return; }
        if (field_on) {
            if ((scan == 0x0eu || ch == 8u) && field_len) { field[--field_len] = 0; dirty = 1; }
            else if (ch >= 32u && ch < 127u && field_len < 62u) {
                char c = (char)ch; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
                if (c == '/') c = '\\';
                field[field_len++] = c; field[field_len] = 0; dirty = 1;
            }
        }
        return;
    }
    if (m->v[0] == KMOU) {
        int x = (int16_t)(m->v[1] >> 16) - wx, y = (int16_t)m->v[1] - wy - 16; unsigned i;
        unsigned left = (m->v[2] >> 24) & 1u, press = left && !prev_left; prev_left = left;
        if (!press || y < BTN_Y || y >= BTN_Y + 24) return;
        for (i = 0; i < 3u; ++i) if (btn[i] && x >= btn_x(i) && x < btn_x(i) + BTN_W) { btn_fn[i](); return; }
    }
}

/* ---- start ------------------------------------------------------------------------ */
static int load(void)
{
    uint32_t st[2]; int32_t fd, r; uint32_t got = 0;
    if (gui_call(ATOS_CALL_STAT, 0, 0, arcpath, st) < 0) return -1;
    arc_size = st[0];
    arc = (uint8_t *)up_alloc(arc_size + 16u);
    if (!arc) return -2;
    fd = gui_call(ATOS_CALL_OPEN, 0, 0, arcpath, 0);
    if (fd < 0) return -1;
    while (got < arc_size) {
        uint32_t want = arc_size - got; if (want > 65536u) want = 65536u;
        r = gui_call(ATOS_CALL_READ, (uint32_t)fd, want, arc + got, 0);
        if (r <= 0) break;
        got += (uint32_t)r;
        if ((got & 0x3ffffu) < 65536u) { say(2, "READING THE ARCHIVE...", 0); paint(); pump(); }
    }
    (void)gui_call(ATOS_CALL_CLOSE, (uint32_t)fd, 0, 0, 0);
    up_memset(arc + got, 0, 16);
    return got == arc_size ? 0 : -1;
}
static void ask(void)
{
    char v[12], b[58], k1[16];
    say(0, "ARCHIVE: ", arcbase);
    scat(line[0], "  (", sizeof line[0]); scat(line[0], up_type_name(type), sizeof line[0]); scat(line[0], ")", sizeof line[0]);
    unum(v, c_files); b[0] = 0; scat(b, v, sizeof b); scat(b, c_files == 1u ? " FILE" : " FILES", sizeof b);
    if (c_dirs) { scat(b, ", ", sizeof b); unum(v, c_dirs); scat(b, v, sizeof b); scat(b, c_dirs == 1u ? " FOLDER" : " FOLDERS", sizeof b); }
    kb(k1, c_bytes); scat(b, ", ", sizeof b); scat(b, k1, sizeof b);
    say(1, b, 0);
    if (c_skip) { unum(v, c_skip); b[0] = 0; scat(b, v, sizeof b); scat(b, " CANNOT BE UNPACKED (METHOD)", sizeof b); say(2, b, 0); }
    say(4, "UNPACK TO (EDIT, OR CHOOSE HERE):", 0);
    /* default: a new folder named after the archive, unless everything already
       sits in one top folder */
    copytext(field, arcdir, sizeof field);
    if (top_state != 1) {
        char t[13]; unsigned k, l = slen(arcbase);
        for (k = 0; k < l && arcbase[k] != '.'; ++k) {}
        make83(t, arcbase, k);
        if (slen(field) && field[slen(field) - 1u] != '\\') scat(field, "\\", sizeof field);
        scat(field, t, sizeof field);
    }
    field_len = slen(field); field_on = 1;
    title[0] = 0; scat(title, "UNPACK ARCHIVE?", sizeof title);
    (void)gfx(21, (uint32_t)(uintptr_t)title, 0, 0);
    buttons("UNPACK", start_check, "HERE", here, "CANCEL", cancel);
}

int app_main(void)
{
    char args[64]; unsigned i, cut = 0; int32_t g;
    t_start = hires();
    gfx_pid = lookup("SYSTEM.GFX"); if (gfx_pid < 0) return 1;
    my_pid = (uint32_t)gui_call(ATOS_CALL_GETPID, 0, 0, 0, 0);
    if (!arena_init()) return 1;
    list = (gui_draw_t *)up_alloc(LIST_MAX * sizeof(*list));
    maps = (map_t *)up_alloc(MAP_MAX * sizeof(map_t));
    if (!list || !maps) return 1;
    zero(args, sizeof args);
    (void)gui_call(ATOS_CALL_ARGS, sizeof(args) - 1, 0, args, 0);
    for (i = 0; args[i] == ' '; ++i) {}
    /* "/T path": straight into a new folder named after the archive,
       "/H path": straight next to it (desktop context menu) */
    if (args[i] == '/' && (args[i + 1] == 'T' || args[i + 1] == 'H')) {
        quick = args[i + 1];
        for (i += 2; args[i] == ' '; ++i) {}
    }
    copytext(arcpath, args + i, sizeof arcpath);
    for (i = slen(arcpath); i && arcpath[i - 1u] == ' '; --i) arcpath[i - 1u] = 0;
    for (i = 0; arcpath[i]; ++i) if (arcpath[i] == '\\' || arcpath[i] == ':') cut = i;
    copytext(arcbase, arcpath + (arcpath[cut] == '\\' || arcpath[cut] == ':' ? cut + 1u : 0), sizeof arcbase);
    copytext(arcdir, arcpath, sizeof arcdir);
    arcdir[cut + (arcpath[cut] == ':' ? 1u : 0)] = 0;
    if (!arcdir[0]) { arcdir[0] = '\\'; arcdir[1] = 0; }
    if (arcdir[1] == ':' && !arcdir[2]) { arcdir[2] = '\\'; arcdir[3] = 0; }
    g = gfx(30, 0, 0, 0);
    if (g > 0) { wx = ((int)((uint32_t)g >> 16) - (int)WW) / 2; wy = ((int)(uint16_t)g - (int)WH - 16) / 3; if (wy < 24) wy = 24; }
    if (gfx(20, ((uint32_t)(uint16_t)wx << 16) | (uint16_t)wy, (WW << 16) | (WH + 16), 0) < 0) return 2;
    title[0] = 0; scat(title, "UNPACK", sizeof title);
    (void)gfx(21, (uint32_t)(uintptr_t)title, 0, 0);
    buttons(0, 0, 0, 0, "CANCEL", cancel);
    say(0, "ARCHIVE: ", arcbase);
    paint();
    (void)gfx(32, 0, 0, my_pid);
    if (!arcpath[0]) { say(1, "NO ARCHIVE GIVEN.", 0); buttons(0, 0, 0, 0, "CLOSE", cancel); }
    else {
        int r = load();
        say(2, 0 ? "" : "", 0);
        if (r == -2) { say(1, "NOT ENOUGH MEMORY FOR THIS ARCHIVE.", 0); buttons(0, 0, 0, 0, "CLOSE", cancel); }
        else if (r < 0) { say(1, "CANNOT READ THE FILE.", 0); buttons(0, 0, 0, 0, "CLOSE", cancel); }
        else {
            type = up_detect(arc, arc_size, arcbase);
#ifdef UP_RAR_ONLY
            if (type != UP_RAR) type = UP_UNKNOWN;
#else
            if (type == UP_RAR) {           /* hand over to UNRAR.APP, same arguments */
                gui_spawn_t sp; zero(&sp, sizeof sp);
                copytext(sp.path, "\\SYSTEM\\APP\\UNRAR.APP", sizeof sp.path);
                copytext(sp.args, args, sizeof sp.args);
                (void)gui_call(ATOS_CALL_SPAWN_ASYNC, 0, 0, &sp, 0);
                quit = 1; type = -1;
            }
#endif
            if (type == UP_UNKNOWN) { say(1, "NOT AN ARCHIVE THIS PROGRAM KNOWS.", 0); buttons(0, 0, 0, 0, "CLOSE", cancel); }
            else if (type > 0) {
                say(2, "LOOKING INSIDE...", 0); paint();
                c_files = c_dirs = c_bytes = c_skip = 0; top_state = 0;
                r = run_pass(PASS_LIST);
                say(2, "", 0);
                c_total = c_files;
                if (r < 0 && !c_files) { say(1, "THE ARCHIVE IS DAMAGED.", 0); buttons(0, 0, 0, 0, "CLOSE", cancel); }
                else {
                    ask();
                    if (quick == 'H') here();
                    else if (quick == 'T') {        /* the field without the one-folder shortcut */
                        char t[13]; unsigned k, l = slen(arcbase);
                        for (k = 0; k < l && arcbase[k] != '.'; ++k) {}
                        make83(t, arcbase, k);
                        copytext(field, arcdir, sizeof field);
                        if (slen(field) && field[slen(field) - 1u] != '\\') scat(field, "\\", sizeof field);
                        scat(field, t, sizeof field); field_len = slen(field);
                        start_check();
                    }
                }
            }
        }
    }
    while (!quit) {
        pump();
        if (quit) break;
        if (dirty) paint();
        pause_tick();
    }
    (void)gfx(20, 0, 0, 0);
    (void)gui_call(ATOS_CALL_FREE, 0, 0, arena, 0);
    return 0;
}
