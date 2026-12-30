/* NETWORK.APP - TCP/IP and drive N: settings (29.12.2026).
 * Page TCP/IP: live state of NET.SYS (address, mask, gateway, DNS, MAC,
 * frames), DHCP or a static address, DNS server, host name.
 * Page SHARE N:: the SMB2 share of drive N: (server, share, user, password,
 * domain, port).
 * APPLY writes \SYSTEM\NET.CFG (and \SYSTEM\SMB.CFG when the share page was
 * touched or the file exists) and asks the kernel (ATOS_CALL_NET d1=1) to
 * make NET.SYS / SMB.SYS re-read them: no restart needed.
 * Keys: TAB / arrows = next field, F1 / F2 = page, ENTER = APPLY, ESC = close.
 */
#include "app_abi.h"
#include "gui_app.h"
#include "atos_net.h"

#define LIST_MAX 64u
#define WW 336u
#define WH 344u
#define KKEY 0x4b4b4559u
#define KMOU 0x4b4d4f55u
#define WCLS 0x57434c53u
#define WMOV 0x574d4f56u
#define FX 128              /* field box x */
#define FW 200u             /* field box width */
#define ROW0_NET 152
#define ROW0_SMB 124
#define ROW_H 24
#define BTN_Y 284

static int32_t gfx_pid;
static uint32_t my_pid;
static gui_draw_t *list;
static unsigned n, quit, dirty = 1, page, focus, prev_left;
static int wx = 160, wy = 80;
static char status[40];
static gui_message_t pending[32];
static unsigned head, tail;
static atos_net_status_t st;
static uint32_t st_poll;

/* fields: page 0 = 0..4, page 1 = 5..10 */
#define F_IP 0u
#define F_MASK 1u
#define F_GW 2u
#define F_DNS 3u
#define F_HOST 4u
#define F_SERVER 5u
#define F_SHARE 6u
#define F_USER 7u
#define F_PASS 8u
#define F_DOMAIN 9u
#define F_PORT 10u
#define F_SNAME 11u
#define F_SPATH 12u
#define F_SUSER 13u
#define F_SPASS 14u
#define FIELDS 15u
static char field[FIELDS][40];
static uint8_t dhcp = 1, smb_touched, smb_file;
static uint8_t srv_on, srv_ro, srv_touched, srv_file;

static const char *field_label(unsigned f)
{
    switch (f) {
    case F_IP: return "IP ADDRESS"; case F_MASK: return "SUBNET MASK"; case F_GW: return "GATEWAY";
    case F_DNS: return "DNS SERVER"; case F_HOST: return "HOST NAME"; case F_SERVER: return "SERVER";
    case F_SHARE: return "SHARE"; case F_USER: return "USER"; case F_PASS: return "PASSWORD";
    case F_DOMAIN: return "DOMAIN"; case F_PORT: return "PORT";
    case F_SNAME: return "SHARE NAME"; case F_SPATH: return "FOLDER"; case F_SUSER: return "USER";
    case F_SPASS: return "PASSWORD"; default: return "?";
    }
}
static unsigned field_max(unsigned f)
{
    if (f <= F_DNS) return 15u;
    if (f == F_HOST) return 15u;
    if (f == F_PORT) return 5u;
    if (f == F_SNAME) return 12u;
    return 23u;                         /* fits the 200 px box */
}
static unsigned first_field(void) { return page == 2 ? F_SNAME : page ? F_SERVER : F_IP; }
static unsigned last_field(void) { return page == 2 ? F_SPASS : page ? F_PORT : F_HOST; }
static int field_enabled(unsigned f) { return !(page == 0 && dhcp && f <= F_GW); }

/* --- messages ----------------------------------------------------------------- */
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
static void message(const char *s) { copytext(status, s, sizeof status); dirty = 1; }

/* --- text helpers ------------------------------------------------------------- */
static unsigned slen(const char *s) { unsigned k = 0; while (s[k]) ++k; return k; }
static void cat(char *d, unsigned cap, const char *s)
{ unsigned k = slen(d), i = 0; while (s[i] && k + 1u < cap) d[k++] = s[i++]; d[k] = 0; }
static void ip_text(char *o, unsigned cap, uint32_t ip)
{
    char t[8]; unsigned b;
    o[0] = 0;
    for (b = 0; b < 4u; ++b) {
        number(t, (ip >> (24u - 8u * b)) & 255u);
        cat(o, cap, t);
        if (b < 3u) cat(o, cap, ".");
    }
}
static uint32_t parse_ip(const char *v, int *ok)
{
    uint32_t ip = 0, part = 0; unsigned i, dots = 0, digits = 0;
    *ok = 0;
    for (i = 0; v[i]; ++i) {
        char c = v[i];
        if (c >= '0' && c <= '9') { part = part * 10u + (uint32_t)(c - '0'); if (part > 255u || ++digits > 3u) return 0; }
        else if (c == '.' && digits && dots < 3u) { ip = ip << 8 | part; part = 0; digits = 0; ++dots; }
        else return 0;
    }
    if (dots != 3u || !digits) return 0;
    *ok = 1;
    return ip << 8 | part;
}
static int valid_mask(uint32_t m)
{
    uint32_t inv = ~m;
    return m && ((inv + 1u) & inv) == 0u;      /* ones then zeros */
}

/* --- configuration files ---------------------------------------------------- */
static int32_t read_file(const char *path, char *buf, unsigned cap)
{
    uint32_t sz[2]; unsigned at = 0; int32_t fd;
    if (gui_call(ATOS_CALL_STAT, 0, 0, (void *)path, sz) < 0) return -1;
    if (sz[0] >= cap) return -1;
    fd = gui_call(ATOS_CALL_OPEN, 0, 0, (void *)path, 0);
    if (fd < 0) return -1;
    while (at < sz[0]) { int32_t r = gui_call(ATOS_CALL_READ, (uint32_t)fd, sz[0] - at, buf + at, 0); if (r <= 0) break; at += (unsigned)r; }
    (void)gui_call(ATOS_CALL_CLOSE, (uint32_t)fd, 0, 0, 0);
    buf[at] = 0;
    return (int32_t)at;
}
static int key_is(const char *k, unsigned kl, const char *want)
{
    unsigned i;
    for (i = 0; i < kl; ++i) { char c = k[i]; if (c >= 'a' && c <= 'z') c = (char)(c - 32); if (c != want[i]) return 0; }
    return want[kl] == 0;
}
/* calls back with each KEY=VALUE line */
static void parse_cfg(const char *t, int32_t len, void (*cb)(const char *, unsigned, const char *, unsigned))
{
    int32_t i = 0;
    while (i < len) {
        int32_t a = i, eq = -1, e;
        while (i < len && t[i] != '\n' && t[i] != '\r') { if (eq < 0 && t[i] == '=') eq = i; ++i; }
        e = i;
        while (i < len && (t[i] == '\n' || t[i] == '\r')) ++i;
        if (eq < 0 || t[a] == '#' || t[a] == ';') continue;
        {   const char *v = t + eq + 1; unsigned vl = (unsigned)(e - eq - 1), kl = (unsigned)(eq - a);
            while (kl && t[a + (int32_t)kl - 1] == ' ') --kl;
            while (vl && *v == ' ') { ++v; --vl; }
            while (vl && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) --vl;
            cb(t + a, kl, v, vl); }
    }
}
static void set_field(unsigned f, const char *v, unsigned vl)
{
    unsigned i, mx = field_max(f);
    for (i = 0; i < vl && i < mx; ++i) field[f][i] = v[i];
    field[f][i] = 0;
}
static void net_key(const char *k, unsigned kl, const char *v, unsigned vl)
{
    if (key_is(k, kl, "DHCP")) dhcp = (uint8_t)(vl && v[0] != '0' && v[0] != 'N' && v[0] != 'n');
    else if (key_is(k, kl, "IP")) set_field(F_IP, v, vl);
    else if (key_is(k, kl, "MASK")) set_field(F_MASK, v, vl);
    else if (key_is(k, kl, "GW")) set_field(F_GW, v, vl);
    else if (key_is(k, kl, "DNS")) set_field(F_DNS, v, vl);
    else if (key_is(k, kl, "HOSTNAME")) set_field(F_HOST, v, vl);
}
static void smb_key(const char *k, unsigned kl, const char *v, unsigned vl)
{
    if (key_is(k, kl, "SERVER")) set_field(F_SERVER, v, vl);
    else if (key_is(k, kl, "SHARE")) set_field(F_SHARE, v, vl);
    else if (key_is(k, kl, "USER")) set_field(F_USER, v, vl);
    else if (key_is(k, kl, "PASSWORD")) set_field(F_PASS, v, vl);
    else if (key_is(k, kl, "DOMAIN")) set_field(F_DOMAIN, v, vl);
    else if (key_is(k, kl, "PORT")) set_field(F_PORT, v, vl);
}
static void srv_key(const char *k, unsigned kl, const char *v, unsigned vl)
{
    if (key_is(k, kl, "ENABLE")) srv_on = (uint8_t)(vl && v[0] != '0' && v[0] != 'N' && v[0] != 'n');
    else if (key_is(k, kl, "READONLY")) srv_ro = (uint8_t)(vl && v[0] != '0' && v[0] != 'N' && v[0] != 'n');
    else if (key_is(k, kl, "NAME")) set_field(F_SNAME, v, vl);
    else if (key_is(k, kl, "PATH")) set_field(F_SPATH, v, vl);
    else if (key_is(k, kl, "USER")) set_field(F_SUSER, v, vl);
    else if (key_is(k, kl, "PASSWORD")) set_field(F_SPASS, v, vl);
}
static void load_config(void)
{
    static char t[1024];
    int32_t len;
    unsigned f;
    for (f = 0; f < FIELDS; ++f) field[f][0] = 0;
    copytext(field[F_HOST], "ATARI", sizeof field[F_HOST]);
    copytext(field[F_PORT], "445", sizeof field[F_PORT]);
    dhcp = 1;
    len = read_file("\\SYSTEM\\NET.CFG", t, sizeof t);
    if (len > 0) parse_cfg(t, len, net_key);
    len = read_file("\\SYSTEM\\SMB.CFG", t, sizeof t);
    smb_file = len >= 0;
    if (len > 0) parse_cfg(t, len, smb_key);
    copytext(field[F_SNAME], "ATARI", sizeof field[F_SNAME]);
    copytext(field[F_SPATH], "C:\\", sizeof field[F_SPATH]);
    len = read_file("\\SYSTEM\\SMBD.CFG", t, sizeof t);
    srv_file = len >= 0;
    if (len > 0) parse_cfg(t, len, srv_key);
    /* no NET.CFG yet: start the static fields from what DHCP gave */
    if (!field[F_IP][0] && st.present && st.ip) {
        ip_text(field[F_IP], sizeof field[F_IP], st.ip);
        ip_text(field[F_MASK], sizeof field[F_MASK], st.mask);
        if (st.gw) ip_text(field[F_GW], sizeof field[F_GW], st.gw);
    }
}
static void line(char *o, unsigned cap, const char *key, const char *val)
{ cat(o, cap, key); cat(o, cap, "="); cat(o, cap, val); cat(o, cap, "\r\n"); }
static int save_file(const char *path, const char *text)
{
    int32_t r = gui_call(ATOS_CALL_SAVE, slen(text), 0, (void *)path, (void *)text);
    if (r < 0) {
        char t[40]; char d[12];
        copytext(t, r == -6 ? "DISK READ-ONLY (SETTINGS > VOL)" : "SAVE FAILED rc=", sizeof t);
        if (r != -6) { number(d, (uint32_t)-r); cat(t, sizeof t, "-"); cat(t, sizeof t, d); }
        message(t);
        return 0;
    }
    return 1;
}
static void apply(void)
{
    static char t[512];
    int ok; uint32_t ip = 0, mask = 0;
    int32_t r;
    /* check before anything is written */
    if (!dhcp) {
        ip = parse_ip(field[F_IP], &ok);
        if (!ok || !ip) { page = 0; focus = F_IP; message("WRONG IP ADDRESS"); return; }
        mask = parse_ip(field[F_MASK], &ok);
        if (!ok || !valid_mask(mask)) { page = 0; focus = F_MASK; message("WRONG SUBNET MASK"); return; }
        if (field[F_GW][0]) {
            uint32_t gw = parse_ip(field[F_GW], &ok);
            if (!ok) { page = 0; focus = F_GW; message("WRONG GATEWAY"); return; }
            if ((gw & mask) != (ip & mask)) { page = 0; focus = F_GW; message("GATEWAY OUTSIDE THE SUBNET"); return; }
        }
    }
    if (field[F_DNS][0]) { (void)parse_ip(field[F_DNS], &ok); if (!ok) { page = 0; focus = F_DNS; message("WRONG DNS SERVER"); return; } }
    if (smb_touched && (field[F_SERVER][0] || field[F_SHARE][0]) && (!field[F_SERVER][0] || !field[F_SHARE][0])) {
        page = 1; focus = field[F_SERVER][0] ? F_SHARE : F_SERVER; message("SERVER AND SHARE NEEDED"); return; }
    if (srv_on) {
        if (!field[F_SNAME][0]) { page = 2; focus = F_SNAME; message("SHARE NAME NEEDED"); return; }
        if (!(field[F_SPATH][0] == 'C' || field[F_SPATH][0] == 'c') || field[F_SPATH][1] != ':') {
            page = 2; focus = F_SPATH; message("FOLDER MUST BE ON C:"); return; }
        if (!field[F_SUSER][0] || !field[F_SPASS][0]) { page = 2; focus = field[F_SUSER][0] ? F_SPASS : F_SUSER; message("USER AND PASSWORD NEEDED"); return; }
    }
    t[0] = 0;
    cat(t, sizeof t, "# ATOS network (NETWORK.APP)\r\n");
    line(t, sizeof t, "DHCP", dhcp ? "1" : "0");
    line(t, sizeof t, "IP", field[F_IP]); line(t, sizeof t, "MASK", field[F_MASK]);
    line(t, sizeof t, "GW", field[F_GW]); line(t, sizeof t, "DNS", field[F_DNS]);
    line(t, sizeof t, "HOSTNAME", field[F_HOST]);
    if (!save_file("\\SYSTEM\\NET.CFG", t)) return;
    if (smb_touched || smb_file) {
        t[0] = 0;
        cat(t, sizeof t, "# ATOS drive N: (NETWORK.APP)\r\n");
        line(t, sizeof t, "SERVER", field[F_SERVER]); line(t, sizeof t, "SHARE", field[F_SHARE]);
        line(t, sizeof t, "USER", field[F_USER]); line(t, sizeof t, "PASSWORD", field[F_PASS]);
        line(t, sizeof t, "DOMAIN", field[F_DOMAIN]); line(t, sizeof t, "PORT", field[F_PORT][0] ? field[F_PORT] : "445");
        if (!save_file("\\SYSTEM\\SMB.CFG", t)) return;
        smb_file = 1; smb_touched = 0;
    }
    if (srv_touched || srv_file) {
        t[0] = 0;
        cat(t, sizeof t, "# ATOS sharing for Windows (NETWORK.APP)\r\n");
        line(t, sizeof t, "ENABLE", srv_on ? "1" : "0"); line(t, sizeof t, "NAME", field[F_SNAME]);
        line(t, sizeof t, "PATH", field[F_SPATH]); line(t, sizeof t, "READONLY", srv_ro ? "1" : "0");
        line(t, sizeof t, "USER", field[F_SUSER]); line(t, sizeof t, "PASSWORD", field[F_SPASS]);
        if (!save_file("\\SYSTEM\\SMBD.CFG", t)) return;
        srv_file = 1; srv_touched = 0;
    }
    r = gui_call(ATOS_CALL_NET, 1u, 0, 0, 0);
    if (r < 0) message("SAVED - ACTIVE AFTER RESTART");
    else if (!(r & 1)) message("SAVED - NO NETUSBEE FOUND");
    else if (field[F_SERVER][0] && !(r & 2)) message("NETWORK SET - SHARE NOT LOADED");
    else if (srv_on && !(r & 4)) message("SHARING NOT STARTED");
    else if (page == 2) message(srv_on ? "SHARING ON" : "SHARING OFF");
    else message(dhcp ? "APPLIED - ASKING DHCP" : "APPLIED - STATIC ADDRESS");
    st_poll = hires() - 20000u;           /* refresh the state at once */
}

/* --- drawing ------------------------------------------------------------------ */
static void add(unsigned kind, int x, int y, unsigned w, unsigned h, unsigned color, const char *s)
{
    gui_draw_t *d; if (n >= LIST_MAX) return; d = &list[n++]; zero(d, sizeof *d);
    d->kind = (uint16_t)kind; d->x = (int16_t)x; d->y = (int16_t)y;
    d->w = (uint16_t)w; d->h = (uint16_t)h; d->color = (uint16_t)color; d->background = 1;
    if (s) copytext(d->text, s, sizeof d->text);
}
static void text(int x, int y, const char *s) { add(GUI_TEXT, x, y, 0, 0, 0, s); }
static void button(int x, int y, unsigned w, const char *s) { add(GUI_BEVEL, x, y, w, 22, 0, 0); text(x + 6, y + 3, s); }
static int field_y(unsigned f)
{
    if (f >= F_SNAME) return ROW0_NET + (int)(f - F_SNAME) * ROW_H;
    return f >= F_SERVER ? ROW0_SMB + (int)(f - F_SERVER) * ROW_H : ROW0_NET + (int)f * ROW_H;
}
static void draw_field(unsigned f)
{
    char v[40]; int y = field_y(f); unsigned i;
    text(8, y + 3, field_label(f));
    add(GUI_BEVEL, FX, y, FW, 20, 0, 0);
    list[n - 1].reserved = 1;                         /* sunken = editable box */
    if (!field_enabled(f)) copytext(v, "(FROM DHCP)", sizeof v);
    else if (f == F_PASS || f == F_SPASS) { for (i = 0; field[f][i] && i < 23u; ++i) v[i] = '*'; v[i] = 0; }
    else if (f == F_DNS && dhcp && !field[f][0]) copytext(v, "(FROM DHCP)", sizeof v);
    else copytext(v, field[f], sizeof v);
    if (f == focus && field_enabled(f)) cat(v, sizeof v, "_");
    text(FX + 6, y + 2, v);
    if (f == focus) add(GUI_FRAME, FX - 2, y - 2, FW + 4, 24, 0, 0);
}
static void kv(int x, int y, const char *k, uint32_t ip)
{
    char t[32];
    copytext(t, k, sizeof t);
    if (ip) { char a[16]; ip_text(a, sizeof a, ip); cat(t, sizeof t, a); } else cat(t, sizeof t, "-");
    text(x, y, t);
}
static void paint(void)
{
    char t[40]; unsigned f;
    n = 0;
    add(GUI_FILL, 0, 0, WW, WH, 1, 0);
    button(4, 8, 104, page == 0 ? "[TCP/IP]" : "TCP/IP");
    button(112, 8, 104, page == 1 ? "[DRIVE N:]" : "DRIVE N:");
    button(220, 8, 108, page == 2 ? "[SHARING]" : "SHARING");
    if (page == 0) {
        add(GUI_FRAME, 8, 38, WW - 16, 78, 0, 0);
        if (!st.present) copytext(t, "STATE: NO NETUSBEE ETHERNET", sizeof t);
        else if (!st.dhcp_enabled) copytext(t, "STATE: STATIC ADDRESS", sizeof t);
        else copytext(t, st.dhcp_state == 3 ? "STATE: DHCP - ADDRESS LEASED" : "STATE: DHCP - SEARCHING...", sizeof t);
        text(16, 44, t);
        kv(16, 62, "IP   ", st.ip); kv(176, 62, "GW  ", st.gw);
        kv(16, 78, "MASK ", st.mask); kv(176, 78, "DNS ", st.dns);
        {   static const char hx[] = "0123456789ABCDEF"; unsigned i, k = 4;
            copytext(t, "MAC ", sizeof t);
            for (i = 0; i < 6u; ++i) { t[k++] = hx[st.mac[i] >> 4]; t[k++] = hx[st.mac[i] & 15u]; if (i < 5u) t[k++] = ':'; }
            t[k] = 0;
            if (st.present) { char d[12]; cat(t, sizeof t, " RX "); number(d, st.frames_in); cat(t, sizeof t, d); }
            text(16, 96, st.present ? t : "INSERT NETUSBEE, RESTART"); }
        button(8, 124, 156, dhcp ? "(o) DHCP (AUTO)" : "( ) DHCP (AUTO)");
        button(172, 124, 156, dhcp ? "( ) STATIC IP" : "(o) STATIC IP");
    } else if (page == 2) {
        add(GUI_FRAME, 8, 38, WW - 16, 78, 0, 0);
        text(16, 44, "THIS ATARI AS A WINDOWS DRIVE");
        if (st.server_state) { text(16, 62, st.served); }
        else text(16, 62, srv_on ? "APPLY TO START SHARING" : "SHARING IS OFF");
        {   char d[12];
            copytext(t, st.server_state == 2 ? "CLIENTS " : "LOGONS ", sizeof t);
            number(d, st.server_state == 2 ? st.server_clients : st.server_logons); cat(t, sizeof t, d);
            cat(t, sizeof t, "  FAILED "); number(d, st.server_failed); cat(t, sizeof t, d);
            text(16, 78, t); }
        text(16, 96, "WINDOWS: MAP NETWORK DRIVE");
        button(8, 124, 156, srv_on ? "[X] SHARE FOLDER" : "[ ] SHARE FOLDER");
        button(172, 124, 156, srv_ro ? "[X] READ ONLY" : "[ ] READ ONLY");
    } else {
        add(GUI_FRAME, 8, 38, WW - 16, 78, 0, 0);
        text(16, 44, "N: = WINDOWS / SAMBA SHARE");
        if (st.smb_state) { copytext(t, "N: ", sizeof t); cat(t, sizeof t, st.share); text(16, 62, t); }
        else text(16, 62, "N: NOT SET UP");
        text(16, 78, st.smb_state == 2 ? "CONNECTED" : st.smb_state == 1 ? "CONNECTS ON FIRST USE" : "FILL IN AND APPLY");
        text(16, 96, "SMB2, NTLMV2 LOGON, SIGNED");
    }
    for (f = first_field(); f <= last_field(); ++f) draw_field(f);
    button(8, BTN_Y, 156, "APPLY [ENTER]");
    button(172, BTN_Y, 156, "CLOSE [ESC]");
    text(8, WH - 38, status[0] ? status : (page ? "PASSWORD SAVED AS PLAIN TEXT" : "TAB = NEXT FIELD, F1-F3 = PAGE"));
    text(8, WH - 20, "ENTER = APPLY   ESC = CLOSE");
    dirty = 0;
    if (gfx(18, (uint32_t)(uintptr_t)list, n, 0) < 0) copytext(status, "DRAW FAILED", sizeof status);
}

/* --- input ---------------------------------------------------------------------- */
static void next_field(int dir)
{
    unsigned a = first_field(), b = last_field(), k;
    for (k = 0; k <= b - a; ++k) {
        if (dir > 0) focus = focus >= b ? a : focus + 1u; else focus = focus <= a ? b : focus - 1u;
        if (field_enabled(focus)) break;
    }
    dirty = 1;
}
static void set_page(unsigned p)
{
    page = p; focus = first_field();
    if (!field_enabled(focus)) next_field(1);
    status[0] = 0; dirty = 1;
}
static void type_char(unsigned ch)
{
    char *v = field[focus]; unsigned l = slen(v);
    if (!field_enabled(focus)) return;
    if (focus <= F_DNS) { if (!((ch >= '0' && ch <= '9') || ch == '.')) return; }
    else if (focus == F_PORT) { if (ch < '0' || ch > '9') return; }
    else if (focus == F_SNAME) { if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '-' || ch == '_')) return; }
    else if (focus == F_HOST) { if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '-')) return; }
    else if (ch < 32u || ch > 126u) return;
    if (l >= field_max(focus)) return;
    v[l] = (char)ch; v[l + 1] = 0;
    if (focus >= F_SNAME) srv_touched = 1;
    else if (focus >= F_SERVER) smb_touched = 1;
    status[0] = 0; dirty = 1;
}
static void backspace(void)
{
    unsigned l = slen(field[focus]);
    if (!field_enabled(focus) || !l) return;
    field[focus][l - 1] = 0;
    if (focus >= F_SNAME) srv_touched = 1;
    else if (focus >= F_SERVER) smb_touched = 1;
    dirty = 1;
}
static void event(const gui_message_t *m)
{
    if (m->sender) return;
    if (m->v[0] == WCLS) { quit = 1; return; }
    if (m->v[0] == WMOV) { wx = (int16_t)(m->v[1] >> 16); wy = (int16_t)m->v[1]; return; }
    if (m->v[0] == KKEY && ((m->v[1] >> 24) & 255u) == 1u) {
        unsigned scan = m->v[1] & 127u, ch = m->v[2] & 255u;
        if (scan == 0x01) { quit = 1; return; }
        if (scan == 0x3b) { set_page(0); return; }
        if (scan == 0x3c) { set_page(1); return; }
        if (scan == 0x3d) { set_page(2); return; }
        if (scan == 0x0f || scan == 0x50) { next_field(1); return; }
        if (scan == 0x48) { next_field(-1); return; }
        if (scan == 0x1c || ch == 13u) { apply(); dirty = 1; return; }
        if (scan == 0x0e || ch == 8u) { backspace(); return; }
        if (ch >= 32u && ch < 127u) type_char(ch);
        return;
    }
    if (m->v[0] == KMOU) {
        int x = (int16_t)(m->v[1] >> 16) - wx, y = (int16_t)m->v[1] - wy - 16;
        unsigned left = (m->v[2] >> 24) & 1u, press = left && !prev_left;
        unsigned f;
        prev_left = left;
        if (!press || x < 0 || x >= (int)WW || y < 0 || y >= (int)WH) return;
        if (y >= 8 && y < 30) { if (x < 108) set_page(0); else if (x >= 112 && x < 216) set_page(1); else if (x >= 220) set_page(2); return; }
        if (page == 2 && y >= 124 && y < 146) {
            if (x < 164) srv_on = (uint8_t)!srv_on; else if (x >= 172) srv_ro = (uint8_t)!srv_ro;
            srv_touched = 1; status[0] = 0; dirty = 1; return;
        }
        if (page == 0 && y >= 124 && y < 146) {
            dhcp = (uint8_t)(x < 168);
            if (!field_enabled(focus)) next_field(1);
            status[0] = 0; dirty = 1; return;
        }
        if (y >= BTN_Y && y < BTN_Y + 22) { if (x < 164) { apply(); dirty = 1; } else if (x >= 172) quit = 1; return; }
        for (f = first_field(); f <= last_field(); ++f) {
            int fy = field_y(f);
            if (y >= fy && y < fy + 20 && x >= 8 && x < FX + (int)FW) { if (field_enabled(f)) { focus = f; dirty = 1; } return; }
        }
    }
}
static void refresh_state(void)
{
    atos_net_status_t s;
    unsigned i, changed = 0;
    zero(&s, sizeof s);
    if (gui_call(ATOS_CALL_NET, 0, sizeof s, &s, 0) < 0) return;
    for (i = 0; i < sizeof s; ++i) if (((uint8_t *)&s)[i] != ((uint8_t *)&st)[i]) { changed = 1; break; }
    if (changed) { for (i = 0; i < sizeof s; ++i) ((uint8_t *)&st)[i] = ((uint8_t *)&s)[i]; dirty = 1; }
}

int app_main(void)
{
    gui_message_t m; int32_t g; unsigned budget;
    gfx_pid = lookup("SYSTEM.GFX"); if (gfx_pid < 0) return 1;
    my_pid = (uint32_t)gui_call(ATOS_CALL_GETPID, 0, 0, 0, 0); if ((int32_t)my_pid <= 0) return 1;
    list = (gui_draw_t *)(uintptr_t)(uint32_t)gui_call(ATOS_CALL_ALLOC, LIST_MAX * sizeof(*list), 1, 0, 0);
    if ((int32_t)(uintptr_t)list <= 0) return 1;
    g = gfx(30, 0, 0, 0);
    if (g > 0) { wx = ((int)((uint32_t)g >> 16) - (int)WW) / 2; wy = ((int)(uint16_t)g - (int)WH - 16) / 2; if (wy < 16) wy = 16; }
    if (gfx(20, ((uint32_t)(uint16_t)wx << 16) | (uint16_t)wy, (WW << 16) | (WH + 16), 0) < 0) return 2;
    (void)gfx(21, (uint32_t)(uintptr_t)"NETWORK", 0, 0);
    refresh_state();
    load_config();
    set_page(0);
    paint(); (void)gfx(32, 0, 0, my_pid);
    st_poll = hires();
    while (!quit) {
        budget = 0;
        while (budget++ < 16 && (pop(&m) || receive(&m, 0) == 0)) { event(&m); if (quit) break; }
        if (quit) break;
        if ((uint32_t)(hires() - st_poll) >= 12288u) { st_poll = hires(); refresh_state(); }   /* ~1 s */
        if (dirty) paint();
        pause_tick();
    }
    (void)gfx(20, 0, 0, 0);
    (void)gui_call(ATOS_CALL_FREE, 0, 0, list, 0);
    return 0;
}
