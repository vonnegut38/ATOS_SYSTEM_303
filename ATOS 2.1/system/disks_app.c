/* DISKS.APP - disk manager (30.12.2026), in the spirit of Windows Disk
 * Management and the Amiga HDToolBox.
 *
 * Left: the disks (IDE, ACSI, USB stick, floppy A:).  Right: the selected
 * disk - capacity, partition table (AHDI for TOS/EmuTOS, MBR for a PC/USB
 * stick), a map bar and the partition list.
 *   NEW AHDI / NEW MBR  start an empty table (nothing written yet)
 *   ADD                 a partition of SIZE MB (empty = all free space)
 *   DELETE              the selected partition
 *   WRITE               writes the table and formats the new partitions
 *   FORMAT              formats the selected partition (or the floppy)
 * Every write asks for YES.  The boot disk is read only here, and the
 * volumes of a disk go offline before it is written and come back after
 * (ATOS_CALL_DISK, include/atos_disk.h), with the same drive letters.
 * Keys: UP/DOWN disk, LEFT/RIGHT partition, TAB field, ESC close,
 *       F1 NEW AHDI, F2 NEW MBR, F3 ADD, F4 DELETE, F5 FORMAT, F6 WRITE, F7 UNDO.
 */
#include "app_abi.h"
#include "gui_app.h"
#include "atos_disk.h"
#include "diskcore.h"

#define LIST_MAX 80u
#define WW 512u
#define WH 352u
#define KKEY 0x4b4b4559u
#define KMOU 0x4b4d4f55u
#define WCLS 0x57434c53u
#define WMOV 0x574d4f56u
#define FREF 0x46524546u
#define PX 184                /* right panel */
#define PW 320u
#define BAR_Y 46
#define TAB_Y 86
#define FLD_Y 182
#define B1_Y 212
#define B2_Y 240
#define BW 76u
#define FLOPPY_DEV 0xfeu
#define MB 2048u

static int32_t gfx_pid;
static uint32_t my_pid;
static gui_draw_t *list;
static unsigned n, quit, dirty = 1, prev_left, chunky;
static int wx = 64, wy = 40;
static char status[40], status2[40];
static gui_message_t pending[32];
static unsigned head, tail;

static atos_disk_info_t disks[ATOS_DISK_MAX + 1u];
static unsigned ndisks, cur, sel;
static dc_table_t tab;          /* what is on the disk, or the edited copy */
static uint8_t fresh[4];        /* partition added in this session: format on WRITE */
static uint8_t changed, readable;
static char f_size[8], f_label[12];
static unsigned focus;          /* 0 size, 1 label */
static unsigned confirm;        /* 0 none, 1 write, 2 format, 3 floppy */
static char yes[4];

/* --- messages ------------------------------------------------------------------ */
static void copy_message(gui_message_t *d, const gui_message_t *s)
{ unsigned i; for (i = 0; i < sizeof(*d); ++i) ((volatile uint8_t *)d)[i] = ((const uint8_t *)s)[i]; }
static void push(const gui_message_t *m)
{
    if (tail != head && m->v[0] == KMOU) {
        gui_message_t *last = &pending[(tail - 1u) % 32u];
        if (last->v[0] == KMOU && last->v[2] == m->v[2]) { copy_message(last, m); return; }
    }
    if (tail - head < 32u) copy_message(&pending[tail++ % 32u], m);
}
static int pop(gui_message_t *m) { if (head == tail) return 0; copy_message(m, &pending[head++ % 32u]); return 1; }
static int32_t gfx(uint32_t op, uint32_t a, uint32_t b, uint32_t c)
{
    gui_message_t m;
    if (send((uint32_t)gfx_pid, op, a, b, c)) return -1;
    for (;;) {
        if (receive(&m, 1)) return -1;
        if (m.sender == (uint32_t)gfx_pid) return (int32_t)m.v[1];
        push(&m);
    }
}
static unsigned slen(const char *s) { unsigned k = 0; while (s[k]) ++k; return k; }
static void cat(char *d, unsigned cap, const char *s)
{ unsigned k = slen(d), i = 0; while (s[i] && k + 1u < cap) d[k++] = s[i++]; d[k] = 0; }
static void catn(char *d, unsigned cap, uint32_t v) { char t[12]; number(t, v); cat(d, cap, t); }
static void say(const char *a, const char *b) { copytext(status, a, sizeof status); copytext(status2, b ? b : "", sizeof status2); dirty = 1; }
static void size_text(char *o, unsigned cap, uint32_t sectors)
{
    o[0] = 0;
    if (sectors >= 20u * 1024u * MB) { catn(o, cap, sectors / (1024u * MB)); cat(o, cap, " GB"); }
    else if (sectors >= MB) { catn(o, cap, sectors / MB); cat(o, cap, " MB"); }
    else { catn(o, cap, sectors / 2u); cat(o, cap, " KB"); }
}

/* --- disk I/O through the kernel ------------------------------------------------- */
static int io(void *ctx, uint32_t lba, uint32_t count, void *buf, int write)
{
    uint8_t dev = (uint8_t)(uintptr_t)ctx; uint8_t *p = (uint8_t *)buf;
    while (count) {
        uint32_t k = count > 8u ? 8u : count;
        if (gui_call(ATOS_CALL_DISK, write ? 2u : 1u, dev | (k << 16), p, (void *)(uintptr_t)lba) < 0) return 0;
        lba += k; count -= k; p += k * 512u;
    }
    return 1;
}
static void *ctx_of(void) { return (void *)(uintptr_t)disks[cur].dev; }
static int is_floppy(void) { return disks[cur].dev == FLOPPY_DEV; }
static int is_boot(void) { return (disks[cur].flags & ATOS_DISK_BOOT) != 0; }

static void load_disk(void)
{
    unsigned i;
    zero(&tab, sizeof tab); zero(fresh, sizeof fresh); changed = 0; readable = 0; sel = 0;
    confirm = 0;
    if (!ndisks || is_floppy()) { readable = 1; return; }
    readable = (uint8_t)dc_read_table(io, ctx_of(), &tab);
    for (i = 0; i < 4u; ++i) if (tab.p[i].used) { sel = i; break; }
    if (!tab.count) sel = 4u;
}
static void load_disks(void)
{
    int32_t r = gui_call(ATOS_CALL_DISK, 0, ATOS_DISK_MAX, disks, 0);
    ndisks = r > 0 ? (unsigned)r : 0u;
    zero(&disks[ndisks], sizeof disks[0]);
    disks[ndisks].dev = FLOPPY_DEV; disks[ndisks].sectors = 1440u;
    copytext(disks[ndisks].name, "FLOPPY A:", sizeof disks[0].name);
    ++ndisks;
    if (cur >= ndisks) cur = 0;
    load_disk();
}
static uint32_t disk_sectors(void)
{
    uint32_t s = disks[cur].sectors;
    if (!s) s = tab.disk_sectors;
    return s;
}

/* --- drawing ------------------------------------------------------------------- */
static void add(unsigned kind, int x, int y, unsigned w, unsigned h, unsigned color, const char *s)
{
    gui_draw_t *d; if (n >= LIST_MAX) return; d = &list[n++]; zero(d, sizeof *d);
    d->kind = (uint16_t)kind; d->x = (int16_t)x; d->y = (int16_t)y;
    d->w = (uint16_t)w; d->h = (uint16_t)h; d->color = (uint16_t)color; d->background = chunky ? 15u : 1u;
    if (s) copytext(d->text, s, sizeof d->text);
}
static void text(int x, int y, const char *s) { add(GUI_TEXT, x, y, 0, 0, 0, s); }
/* light text on a selection bar: the paper is the bar's colour */
static void text_on(int x, int y, const char *s, unsigned paper) { add(GUI_TEXT, x, y, 0, 0, 1, s); list[n - 1].background = (uint16_t)(chunky ? paper : 0u); }
#define text_inv(x, y, s) text_on(x, y, s, 18u)
static void button(int x, int y, unsigned w, const char *s, int on)
{
    add(GUI_BEVEL, x, y, w, 22, 0, 0);
    if (on) text(x + 4, y + 3, s);
    else if (chunky) { text(x + 4, y + 3, s); list[n - 1].color = 13u; }
    else { char t[16]; unsigned i; copytext(t, s, sizeof t); for (i = 0; t[i]; ++i) if (t[i] != ' ') t[i] = '.'; text(x + 4, y + 3, t); }
}
static unsigned part_color(unsigned i)
{
    static const uint8_t c[4] = {17u, 2u, 19u, 13u};
    return chunky ? c[i & 3u] : 0u;
}
static char part_letter(unsigned i)
{
    /* the volumes of a disk get consecutive letters in table order */
    unsigned k, idx = 0;
    if (!disks[cur].first_letter || changed) return 0;
    for (k = 0; k < i; ++k) if (tab.p[k].used) ++idx;
    if (idx >= disks[cur].volumes) return 0;
    return (char)(disks[cur].first_letter + idx);
}
/* no 64-bit arithmetic: libgcc's helpers are not position independent
   (see system/app_math.c) */
static int bar_x(uint32_t sector, uint32_t total)
{ uint32_t per = total / (PW - 6u) + 1u; return PX + 3 + (int)(sector / per); }
static void draw_bar(void)
{
    uint32_t total = disk_sectors(), i;
    add(GUI_BEVEL, PX, BAR_Y, PW, 30, 0, 0); list[n - 1].reserved = 1;
    if (!total) { text(PX + 8, BAR_Y + 8, "SIZE UNKNOWN"); return; }
    for (i = 0; i < 4u; ++i) {
        const dc_part_t *p = &tab.p[i]; int x0, x1; char t[8];
        if (!p->used) continue;
        x0 = bar_x(p->start, total);
        x1 = bar_x(p->start + p->size, total);
        if (x1 > PX + (int)PW - 3) x1 = PX + (int)PW - 3;
        if (x1 - x0 < 3) x1 = x0 + 3;
        add(GUI_FILL, x0, BAR_Y + 3, (unsigned)(x1 - x0), 24, part_color(i), 0);
        add(GUI_FRAME, x0, BAR_Y + 3, (unsigned)(x1 - x0), 24, sel == i ? (chunky ? 11u : 0u) : 0u, 0);
        if (sel == i) add(GUI_FRAME, x0 + 1, BAR_Y + 4, (unsigned)(x1 - x0 - 2), 22, chunky ? 11u : 1u, 0);
        t[0] = part_letter(i); t[1] = t[0] ? ':' : (char)('1' + i); t[2] = 0;
        if (!t[0]) { t[0] = (char)('1' + i); t[1] = 0; }
        if (x1 - x0 >= 24) text_on(x0 + 4, BAR_Y + 8, t, part_color(i));
    }
}
static void table_row(unsigned i, int y)
{
    char t[40];
    const dc_part_t *p = &tab.p[i];
    char l = part_letter(i);
    t[0] = (char)('1' + i); t[1] = ' '; t[2] = l ? l : '-'; t[3] = l ? ':' : ' '; t[4] = ' '; t[5] = 0;
    { char s[12]; size_text(s, sizeof s, p->size); while (slen(s) < 7u) { unsigned k; for (k = slen(s) + 1u; k; --k) s[k] = s[k - 1u]; s[0] = ' '; } cat(t, sizeof t, s); }
    cat(t, sizeof t, " ");
    cat(t, sizeof t, fresh[i] ? "NEW  " : p->fs == DC_FS_FAT16 ? "FAT16" : p->fs == DC_FS_FAT32 ? "FAT32" :
                    p->fs == DC_FS_FAT12 ? "FAT12" : p->fs == DC_FS_EMPTY ? "EMPTY" : "?    ");
    cat(t, sizeof t, " ");
    cat(t, sizeof t, fresh[i] ? f_label : p->label);
    if (sel == i) { add(GUI_FILL, PX, y - 1, PW, 15, chunky ? 18u : 0u, 0); text_inv(PX + 4, y, t); }
    else text(PX + 4, y, t);
}
static void paint(void)
{
    char t[48]; unsigned i; int y;
    n = 0;
    add(GUI_FILL, 0, 0, WW, WH, chunky ? 15u : 1u, 0);
    /* disks */
    text(8, 6, "DISKS");
    for (i = 0; i < ndisks && i < 9u; ++i) {
        const atos_disk_info_t *d = &disks[i]; char s[12];
        y = 24 + (int)i * 26;
        copytext(t, d->name, 14);
        add(GUI_BEVEL, 4, y, 172, 24, 0, 0);
        if (i == cur) { add(GUI_FILL, 6, y + 2, 168, 20, chunky ? 18u : 0u, 0); }
        size_text(s, sizeof s, d->sectors);
        if (d->dev != FLOPPY_DEV && !d->sectors) copytext(s, "?", sizeof s);
        cat(t, sizeof t, " ");
        while (slen(t) < 21u - slen(s)) cat(t, sizeof t, " ");
        cat(t, sizeof t, s);
        if (i == cur) { text_inv(10, y + 5, t); } else text(10, y + 5, t);
    }
    /* selected disk */
    add(GUI_FRAME, PX - 4, 4, PW + 8, WH - 48, 0, 0);
    if (!ndisks) { text(PX, 10, "NO DISKS"); goto bottom; }
    copytext(t, disks[cur].name, sizeof t);
    if (is_boot()) cat(t, sizeof t, "  (BOOT - READ ONLY)");
    else if (disks[cur].flags & ATOS_DISK_REMOVABLE) cat(t, sizeof t, "  (USB)");
    text(PX, 8, t);
    if (is_floppy()) {
        text(PX, 26, "720 KB DOUBLE SIDED, FAT12");
        text(PX, BAR_Y + 8, "FORMAT ERASES THE DISK IN A:");
        button(PX, B2_Y, BW, "FORMAT", 1);
    } else {
        size_text(t, sizeof t, disk_sectors());
        if (disks[cur].flags & ATOS_DISK_SIZE_EST) cat(t, sizeof t, " (PROBED)");
        cat(t, sizeof t, !readable ? "  NOT READABLE" : tab.scheme == DC_AHDI ? "  AHDI (ATARI)" :
                         tab.scheme == DC_MBR ? "  MBR (PC)" : tab.count ? "  NO TABLE" : "  EMPTY");
        if (changed) cat(t, sizeof t, " *");
        text(PX, 26, t);
        draw_bar();
        y = TAB_Y;
        text(PX + 4, y, "# DRV   SIZE TYPE  LABEL"); y += 16;
        for (i = 0; i < 4u; ++i) if (tab.p[i].used) { table_row(i, y); y += 15; }
        {   uint32_t fr = (tab.scheme != DC_NONE || !tab.count) ? dc_max_new(&tab, disk_sectors()) : 0u;
            if (fr && tab.scheme) {
                char s[12]; copytext(t, "  FREE ", sizeof t); size_text(s, sizeof s, fr); cat(t, sizeof t, s);
                if (tab.scheme == DC_AHDI && disk_sectors() - dc_next_start(&tab) > fr) cat(t, sizeof t, " (512 MB MAX)");
                if (sel == 4u) { add(GUI_FILL, PX, y - 1, PW, 15, chunky ? 18u : 0u, 0); text_inv(PX + 4, y, t); }
                else text(PX + 4, y, t);
            } else if (!tab.count) text(PX + 4, y, "EMPTY: F1 NEW AHDI, F2 NEW MBR");
        }
        /* fields */
        text(PX, FLD_Y + 3, "SIZE MB");
        add(GUI_BEVEL, PX + 64, FLD_Y, 72, 20, 0, 0); list[n - 1].reserved = 1;
        copytext(t, f_size[0] ? f_size : (focus == 0 ? "" : "ALL"), sizeof t); if (focus == 0 && !confirm) cat(t, sizeof t, "_");
        text(PX + 70, FLD_Y + 2, t);
        if (focus == 0) add(GUI_FRAME, PX + 62, FLD_Y - 2, 76, 24, 0, 0);
        text(PX + 146, FLD_Y + 3, "LABEL");
        add(GUI_BEVEL, PX + 194, FLD_Y, 126, 20, 0, 0); list[n - 1].reserved = 1;
        copytext(t, f_label, sizeof t); if (focus == 1 && !confirm) cat(t, sizeof t, "_");
        text(PX + 200, FLD_Y + 2, t);
        if (focus == 1) add(GUI_FRAME, PX + 192, FLD_Y - 2, 130, 24, 0, 0);
        {   int w = !is_boot() && readable;
            button(PX, B1_Y, BW, "NEW AHDI", w);
            button(PX + 81, B1_Y, BW, "NEW MBR", w);
            button(PX + 162, B1_Y, BW, "ADD", w && tab.scheme && tab.count < 4u);
            button(PX + 243, B1_Y, BW, "DELETE", w && sel < 4u && tab.p[sel].used && tab.scheme);
            button(PX, B2_Y, BW, "FORMAT", w && sel < 4u && tab.p[sel].used && !fresh[sel]);
            button(PX + 81, B2_Y, BW, "WRITE", w && changed);
            button(PX + 162, B2_Y, BW, "UNDO", changed);
        }
    }
    button(PX + 243, B2_Y, BW, "CLOSE", 1);
bottom:
    if (confirm) { add(GUI_FILL, 4, WH - 42, WW - 8, 38, chunky ? 11u : 0u, 0); text_on(10, WH - 38, status, 11u); text_on(10, WH - 20, status2, 11u); }
    else { text(10, WH - 38, status); text(10, WH - 20, status2[0] ? status2 : "F1-F7 BUTTONS  TAB FIELD  ESC"); }
    dirty = 0;
    if (gfx(18, (uint32_t)(uintptr_t)list, n, 0) < 0) copytext(status, "DRAW FAILED", sizeof status);
}

/* --- operations ------------------------------------------------------------------ */
static void desktop_refresh(void)
{ int32_t pid = lookup("SYSTEM.DESK"); if (pid > 0) (void)send((uint32_t)pid, FREF, 0, 0, 0); }
static uint32_t parse_mb(void)
{ uint32_t v = 0; unsigned i; for (i = 0; f_size[i]; ++i) v = v * 10u + (uint32_t)(f_size[i] - '0'); return v; }
static void new_table(uint8_t scheme)
{
    if (is_boot() || !readable) return;
    zero(&tab, sizeof tab); zero(fresh, sizeof fresh);
    tab.scheme = scheme; changed = 1; sel = 4u;
    say(scheme == DC_AHDI ? "NEW AHDI TABLE (TOS/EMUTOS, FAT16)" : "NEW MBR TABLE (PC/USB, FAT32)", "ADD PARTITIONS, THEN WRITE");
}
static void add_part(void)
{
    uint32_t mx = dc_max_new(&tab, disk_sectors()), want = parse_mb() * MB;
    unsigned i;
    if (is_boot() || !tab.scheme || tab.count >= 4u) return;
    if (!mx) { say("NO FREE SPACE", 0); return; }
    if (!want || want > mx) want = mx;
    if (tab.scheme == DC_MBR) want = want / DC_MBR_ALIGN * DC_MBR_ALIGN;
    if (want < 8u * MB) { say("SMALLEST PARTITION: 8 MB", 0); return; }
    for (i = 0; i < 4u && tab.p[i].used; ++i) {}
    zero(&tab.p[i], sizeof tab.p[i]);
    tab.p[i].used = 1; tab.p[i].start = dc_next_start(&tab); tab.p[i].size = want;
    tab.p[i].type = tab.scheme == DC_MBR ? (want >= 512u * MB ? 0x0cu : 0x0eu) : 0u;
    tab.p[i].fs = tab.scheme == DC_MBR && want >= 512u * MB ? DC_FS_FAT32 : DC_FS_FAT16;
    tab.count++; fresh[i] = 1; changed = 1; sel = i;
    f_size[0] = 0;
    say(tab.p[i].fs == DC_FS_FAT32 ? "ADDED (FAT32)" : "ADDED (FAT16)", "WRITE SAVES THE TABLE");
}
static void delete_part(void)
{
    if (is_boot() || sel >= 4u || !tab.p[sel].used) return;
    zero(&tab.p[sel], sizeof tab.p[sel]); fresh[sel] = 0; tab.count--; changed = 1;
    /* entries stay in table order; the hole is reused by the next ADD */
    sel = 4u;
    say("PARTITION DELETED", "WRITE SAVES THE TABLE");
}
static unsigned last_pct;
static void progress(uint32_t done, uint32_t total)
{
    unsigned pct = total ? (unsigned)(total > 40000000u ? done / (total / 100u) : done * 100u / total) : 100u;
    char t[24];
    if (pct == last_pct) return;
    last_pct = pct;
    copytext(t, "FORMATTING ", sizeof t); catn(t, sizeof t, pct); cat(t, sizeof t, "%");
    copytext(status2, t, sizeof status2); paint();
}
static int format_part(unsigned i)
{
    const dc_part_t *p = &tab.p[i];
    int fat32 = tab.scheme == DC_MBR && (p->type == 0x0bu || p->type == 0x0cu);
    int r;
    last_pct = 999u;
    r = dc_format(io, ctx_of(), p->start, p->size, fat32, tab.scheme == DC_AHDI, f_label[0] ? f_label : "ATOS",
                  hires() ^ (uint32_t)(p->start * 2654435761u), progress);
    return r;
}
static void finish(const char *a, const char *b)
{
    int32_t v = gui_call(ATOS_CALL_DISK, 4u, disks[cur].dev, 0, 0);
    unsigned keep = cur;
    load_disks(); cur = keep < ndisks ? keep : 0; load_disk();
    desktop_refresh();
    if (v > 0 && a) {
        char t[40]; copytext(t, b ? b : "", sizeof t);
        if (!b) { copytext(t, "VOLUMES ONLINE: ", sizeof t); catn(t, sizeof t, (uint32_t)v); }
        say(a, t);
    } else say(a, b);
}
static void do_write(void)
{
    unsigned i; int32_t r;
    r = gui_call(ATOS_CALL_DISK, 3u, disks[cur].dev, 0, 0);
    if (r < 0) { say("DISK IS IN USE (BOOT?)", 0); return; }
    say("WRITING THE TABLE...", 0); paint();
    if (!dc_write_table(io, ctx_of(), &tab, disk_sectors())) { finish("WRITE FAILED", "THE OLD TABLE MAY BE DAMAGED"); return; }
    for (i = 0; i < 4u; ++i) if (tab.p[i].used && fresh[i]) {
        r = format_part(i);
        if (r <= 0) { finish(r < 0 ? "PARTITION TOO SMALL" : "FORMAT FAILED", 0); return; }
    }
    finish("TABLE WRITTEN", 0);
}
static void do_format(void)
{
    int32_t r = gui_call(ATOS_CALL_DISK, 3u, disks[cur].dev, 0, 0);
    if (r < 0) { say("DISK IS IN USE (BOOT?)", 0); return; }
    r = format_part(sel);
    finish(r > 0 ? "FORMATTED" : r < 0 ? "SIZE NOT POSSIBLE" : "FORMAT FAILED", 0);
}
static void do_floppy(void)
{
    char b[32]; unsigned t, s; int32_t r = 0; int quick = 0;
    for (t = 0; t < 80u && !quick; ++t) {
        for (s = 0; s < 2u; ++s) {
            r = gui_call(ATOS_CALL_FLOPPY_FORMAT, 0, (t << 8) | s, 0, 0);
            if (r == -100 && t == 0u && s == 0u) { quick = 1; break; }
            if (r < 0) break;
        }
        if (r < 0 && !quick) break;
        if (!quick && !(t & 3u)) { copytext(b, "TRACK ", sizeof b); catn(b, sizeof b, t + 1u); cat(b, sizeof b, " / 80"); say("FORMATTING A:", b); paint(); }
    }
    if (r < 0 && !quick) { (void)gui_call(ATOS_CALL_FLOPPY_FORMAT, 2, 0, 0, 0); say(r == -13 ? "DISK IS WRITE PROTECTED" : "FORMAT FAILED", 0); return; }
    say("WRITING THE FILE SYSTEM...", 0); paint();
    r = gui_call(ATOS_CALL_FLOPPY_FORMAT, 1, 2u << 8, f_label, 0);
    { int32_t r2 = gui_call(ATOS_CALL_FLOPPY_FORMAT, 2, 0, 0, 0); if (r >= 0 && r2 < 0) r = r2; }
    desktop_refresh();
    if (r == -13) say("DISK IS WRITE PROTECTED", 0);
    else if (r < 0) say("FORMAT FAILED", 0);
    else say(quick ? "QUICK FORMAT DONE: 720 KB" : "FORMATTED: 720 KB, VERIFIED", 0);
}
static void ask(unsigned what)
{
    char t[40];
    if (what != 3u && (is_boot() || !readable)) return;
    confirm = what; yes[0] = 0;
    copytext(t, what == 1u ? "WRITE TABLE TO " : "ERASE ", sizeof t);
    cat(t, sizeof t, disks[cur].name);
    if (what == 2u) { char l = part_letter(sel); cat(t, sizeof t, " PART "); { char k[2] = {(char)('1' + sel), 0}; cat(t, sizeof t, k); }
        if (l) { char k[4] = {' ', l, ':', 0}; cat(t, sizeof t, k); } }
    copytext(status, t, sizeof status);
    copytext(status2, "ALL DATA LOST. TYPE YES + ENTER", sizeof status2);
    dirty = 1;
}
static void confirmed(void)
{
    unsigned what = confirm;
    confirm = 0;
    if (!(yes[0] == 'Y' && yes[1] == 'E' && yes[2] == 'S' && !yes[3])) { say("CANCELLED", 0); return; }
    if (what == 1u) do_write(); else if (what == 2u) do_format(); else do_floppy();
}

/* --- input ------------------------------------------------------------------------ */
static void pick_disk(unsigned i) { if (i < ndisks && i != cur) { cur = i; load_disk(); status[0] = status2[0] = 0; } dirty = 1; }
static void next_part(int dir)
{
    unsigned k, s = sel;
    for (k = 0; k < 5u; ++k) {
        s = dir > 0 ? (s + 1u) % 5u : (s + 4u) % 5u;
        if (s == 4u || tab.p[s].used) break;
    }
    sel = s; dirty = 1;
}
static void button_hit(int x, int y)
{
    int col = (x - PX) / 81, row = y >= B2_Y && y < B2_Y + 22 ? 2 : y >= B1_Y && y < B1_Y + 22 ? 1 : 0;
    if (!row || x < PX || col > 3) return;
    if (row == 2 && col == 3) { quit = 1; return; }
    if (is_floppy()) { if (row == 2 && col == 0) ask(3u); return; }
    if (row == 1) {
        if (col == 0) new_table(DC_AHDI); else if (col == 1) new_table(DC_MBR);
        else if (col == 2) add_part(); else delete_part();
    } else {
        if (col == 0 && sel < 4u && tab.p[sel].used && !fresh[sel]) ask(2u);
        else if (col == 1 && changed) ask(1u);
        else if (col == 2 && changed) { load_disk(); say("CHANGES UNDONE", 0); }
    }
    dirty = 1;
}
static void type_char(unsigned ch)
{
    if (confirm) { unsigned l = slen(yes); if (ch >= 'a' && ch <= 'z') ch -= 32u; if (l < 3u) { yes[l] = (char)ch; yes[l + 1] = 0; }
        copytext(status2, "TYPE YES + ENTER: ", sizeof status2); cat(status2, sizeof status2, yes); dirty = 1; return; }
    if (focus == 0) { unsigned l = slen(f_size); if (ch >= '0' && ch <= '9' && l < 6u) { f_size[l] = (char)ch; f_size[l + 1] = 0; } }
    else { unsigned l = slen(f_label);
        if (ch >= 'a' && ch <= 'z') ch -= 32u;
        if (((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-') && l < 11u) { f_label[l] = (char)ch; f_label[l + 1] = 0; } }
    dirty = 1;
}
static void backspace(void)
{
    char *v = confirm ? yes : focus ? f_label : f_size; unsigned l = slen(v);
    if (l) v[l - 1] = 0;
    dirty = 1;
}
static void event(const gui_message_t *m)
{
    if (m->sender) return;
    if (m->v[0] == WCLS) { quit = 1; return; }
    if (m->v[0] == WMOV) { wx = (int16_t)(m->v[1] >> 16); wy = (int16_t)m->v[1]; return; }
    if (m->v[0] == KKEY && ((m->v[1] >> 24) & 255u) == 1u) {
        unsigned scan = m->v[1] & 127u, ch = m->v[2] & 255u;
        if (scan == 0x01) { if (confirm) { confirm = 0; say("CANCELLED", 0); } else quit = 1; return; }
        if (scan == 0x1c || ch == 13u) { if (confirm) confirmed(); else if (tab.scheme && tab.count < 4u && focus == 0 && !is_floppy()) add_part(); dirty = 1; return; }
        if (scan == 0x0e || ch == 8u) { backspace(); return; }
        if (!confirm) {
            if (scan == 0x48) { pick_disk(cur ? cur - 1u : ndisks - 1u); return; }
            if (scan == 0x50) { pick_disk(cur + 1u < ndisks ? cur + 1u : 0u); return; }
            if (scan == 0x4b) { next_part(-1); return; }
            if (scan == 0x4d) { next_part(1); return; }
            if (scan == 0x0f) { focus ^= 1u; dirty = 1; return; }
            /* F1..F7 = the buttons, for the keyboard and the Hatari test */
            if (scan >= 0x3b && scan <= 0x41 && !is_floppy()) {
                static const uint8_t bx[7] = {0, 1, 2, 3, 0, 1, 2}, by[7] = {1, 1, 1, 1, 2, 2, 2};
                unsigned k = scan - 0x3bu;
                button_hit(PX + 81 * bx[k] + 4, by[k] == 1 ? B1_Y + 4 : B2_Y + 4); return; }
            if (scan == 0x3f && is_floppy()) { ask(3u); return; }
        }
        if (ch >= 32u && ch < 127u) type_char(ch);
        return;
    }
    if (m->v[0] == KMOU) {
        int x = (int16_t)(m->v[1] >> 16) - wx, y = (int16_t)m->v[1] - wy - 16;
        unsigned left = (m->v[2] >> 24) & 1u, press = left && !prev_left, i;
        prev_left = left;
        if (!press || x < 0 || x >= (int)WW || y < 0 || y >= (int)WH) return;
        if (confirm) { confirm = 0; say("CANCELLED", 0); return; }
        if (x < 178 && y >= 24) { i = (unsigned)(y - 24) / 26u; if (i < ndisks) pick_disk(i); return; }
        if (y >= BAR_Y && y < BAR_Y + 30 && x >= PX && !is_floppy()) {
            uint32_t total = disk_sectors(), at;
            if (!total) return;
            at = (uint32_t)(x > PX + 3 ? x - PX - 3 : 0) * (total / (PW - 6u) + 1u);
            sel = 4u;
            for (i = 0; i < 4u; ++i) if (tab.p[i].used && at >= tab.p[i].start && at < tab.p[i].start + tab.p[i].size) sel = i;
            dirty = 1; return;
        }
        if (y >= TAB_Y + 16 && y < FLD_Y - 8 && x >= PX && !is_floppy()) {
            unsigned row = (unsigned)(y - TAB_Y - 16) / 15u, k = 0;
            sel = 4u;
            for (i = 0; i < 4u; ++i) if (tab.p[i].used) { if (k == row) { sel = i; break; } ++k; }
            dirty = 1; return;
        }
        if (y >= FLD_Y && y < FLD_Y + 20 && !is_floppy()) { if (x >= PX + 64 && x < PX + 136) focus = 0; else if (x >= PX + 194) focus = 1; dirty = 1; return; }
        button_hit(x, y);
    }
}

int app_main(void)
{
    gui_message_t m; int32_t g; unsigned budget;
    gfx_pid = lookup("SYSTEM.GFX"); if (gfx_pid < 0) return 1;
    my_pid = (uint32_t)gui_call(ATOS_CALL_GETPID, 0, 0, 0, 0); if ((int32_t)my_pid <= 0) return 1;
    list = (gui_draw_t *)(uintptr_t)(uint32_t)gui_call(ATOS_CALL_ALLOC, LIST_MAX * sizeof(*list), 1, 0, 0);
    if ((int32_t)(uintptr_t)list <= 0) return 1;
    chunky = (unsigned)(gfx(35u, 0, 0, 0) >= 8);
    g = gfx(30, 0, 0, 0);
    if (g > 0) { wx = ((int)((uint32_t)g >> 16) - (int)WW) / 2; wy = ((int)(uint16_t)g - (int)WH - 16) / 2; if (wy < 16) wy = 16; if (wx < 0) wx = 0; }
    if (gfx(20, ((uint32_t)(uint16_t)wx << 16) | (uint16_t)wy, (WW << 16) | (WH + 16), 0) < 0) return 2;
    (void)gfx(21, (uint32_t)(uintptr_t)"DISKS", 0, 0);
    copytext(f_label, "DATA", sizeof f_label);
    say("READING DISKS...", 0); paint();
    load_disks();
    say("", 0);
    paint(); (void)gfx(32, 0, 0, my_pid);
    while (!quit) {
        budget = 0;
        while (budget++ < 16 && (pop(&m) || receive(&m, 0) == 0)) { event(&m); if (quit) break; }
        if (quit) break;
        if (dirty) paint();
        pause_tick();
    }
    (void)gfx(20, 0, 0, 0);
    (void)gui_call(ATOS_CALL_FREE, 0, 0, list, 0);
    return 0;
}
