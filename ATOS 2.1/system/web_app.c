/* web_app.c - WEB.APP, the ATOS web browser (31.12.2026), stage A.
 *
 * Window: tabs (like Opera), toolbar (back, forward, reload/stop, home,
 * address), the page, a status line.  The whole window is drawn by the app
 * into its own 8 bpp buffer (own fonts, web_render.c) and handed to the
 * window manager in one call (ATOS_CALL 89, BLIT8).
 * Network: ATOS_CALL_NET 2..7 (DNS, TCP; include/atos_net.h), HTTP/1.1.
 * https:// goes through a proxy on a PC (\SYSTEM\WEB.CFG PROXY=host:port,
 * tools/atos_web_proxy.py) until TLS comes (stage D).
 * Keys: Ctrl+T new tab, Ctrl+W close, Ctrl+Tab next tab, Ctrl+L / F6 address,
 * F5 / Ctrl+R reload, Esc stop, Backspace / Alt+Left back, Alt+Right
 * forward, arrows scroll, Shift+arrows or Space a page, Help start page.
 * Mouse: left = open link, right = link in a new tab.
 */
#include "app_abi.h"
#include "gui_app.h"
#include "atos_net.h"
#include "web.h"
#include "web_http.h"
#include "web_img.h"
#include "web_tls.h"
#include "web_ecv.h"
#include "rtc.h"
#include "system_report.h"

#define KKEY 0x4b4b4559u
#define KMOU 0x4b4d4f55u
#define WCLS 0x57434c53u
#define WMOV 0x574d4f56u
#define TABS_MAX 8u
#define HIST 16u
#define HURL 512u
#define TAB_H 22
#define TOOL_H 28
#define STAT_H 17
#define SB_W 12
#define PAGE_Y (TAB_H + TOOL_H)
#define HZ 12288u

static int32_t gfx_pid;
static uint32_t my_pid;
static int W = 640, H = 440, wx = 40, wy = 30;
static uint8_t *fb;
static wsurf_t surf;
static unsigned quit, dirty = 1;
static gui_message_t pending[32];
static unsigned head, tail;
static char proxy_host[128]; static uint16_t proxy_port;
static char home_url[HURL] = "about:start";
static char start_urls[1024];              /* START=url|url: tabs opened at start */
static int css_on = 1;                     /* CSS=0 in WEB.CFG: no external stylesheets */
static int pal_borrowed;                   /* we wrote 236..255 (old kernel): restore at exit */
static int images_on;                      /* IMAGES=: on 040/060 by default, off on the 030 */
static int images_cfg = -1;                /* -1 auto */
static uint8_t real_white;                 /* palette entry of white: transparent image pixels */
static int tls_ready;                      /* CACERTS.BIN loaded: https:// directly (BearSSL) */
static int https_mode;                     /* HTTPS=auto 0 (proxy if set, else direct), 1 direct, 2 proxy */
static int time_known;                     /* 1 battery clock, 2 a server's Date:, 0 none */
static uint32_t ent[32]; static unsigned ent_i;    /* entropy for TLS: timings of events */
static uint32_t tls_max;                   /* longest single TLS step (hires counts) */
static void ent_add(uint32_t v) { unsigned i = ent_i++; ent[i & 31u] ^= v ^ hires() ^ (i << 24); }
static int small_images;                   /* 030: ask the proxy for small, simple images */
static uint8_t *img_buf; static uint32_t img_buf_cap;     /* one downloaded image */
static uint8_t *img_scratch; static uint32_t img_scratch_cap;

typedef struct {
    uint8_t used, pending;                 /* pending: load url when the loader is free */
    char url[URL_MAX];
    char hist[HIST][HURL]; uint8_t nhist, hpos;
    int32_t scroll;
    wpage_t page;
    uint8_t *src; uint32_t src_len, src_cap;
    uint8_t *css; uint32_t css_len, css_cap;   /* the page's external stylesheets */
    uint8_t css_next, plain;
    char charset[24];
    wimgref_t imgtab[WEB_IMG_MAX];             /* the page's images */
    uint8_t *ipool; uint32_t ipool_cap, ipool_used;
    uint8_t img_relayout;                      /* an image changed the layout: lay out again soon */
    uint32_t img_relayout_at;
    uint8_t *pmem; uint32_t pmem_bytes;
    char ctype[48];
} tab_t;
static tab_t tabs[TABS_MAX];
static unsigned ntabs_max = 1, cur;
static uint8_t *arena; static uint32_t slot_bytes;

/* address bar */
static char addr[URL_MAX];
static int addr_focus, addr_fresh;
static char status[160];
static int hover_link;
static int drag_sb; static int drag_y0; static int32_t drag_s0;
static unsigned prev_buttons;

/* --- messages, gfx --------------------------------------------------------------- */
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
static void cat(char *d, uint32_t cap, const char *s)
{ uint32_t k = web_strlen(d), i = 0; while (s[i] && k + 1u < cap) d[k++] = s[i++]; d[k] = 0; }
static void catn(char *d, uint32_t cap, uint32_t v) { char t[12]; number(t, v); cat(d, cap, t); }
static void say(const char *a, const char *b) { status[0] = 0; cat(status, sizeof status, a); if (b) cat(status, sizeof status, b); dirty = 1; }

/* --- files --------------------------------------------------------------------------- */
static int32_t read_file(const char *path, char *buf, uint32_t cap)
{
    uint32_t sz[2] = {0, 0}; int32_t fd; uint32_t at = 0;
    if (gui_call(ATOS_CALL_STAT, 0, 0, (void *)path, sz) < 0) return -1;
    if (sz[0] >= cap) sz[0] = cap - 1u;
    fd = gui_call(ATOS_CALL_OPEN, 0, 0, (void *)path, 0);
    if (fd < 0) return -1;
    while (at < sz[0]) { int32_t r = gui_call(ATOS_CALL_READ, (uint32_t)fd, sz[0] - at, buf + at, 0); if (r <= 0) break; at += (uint32_t)r; }
    (void)gui_call(ATOS_CALL_CLOSE, (uint32_t)fd, 0, 0, 0);
    buf[at] = 0;
    return (int32_t)at;
}
static void load_config(void)
{
    static char t[2048]; char *p = t;
    if (read_file("\\SYSTEM\\WEB.CFG", t, sizeof t) <= 0) return;
    while (*p) {
        char *k = p, *v, *e; uint32_t i;
        while (*p && *p != '\n') ++p;
        e = p; if (*p) *p++ = 0;
        while (e > k && (e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        if (*k == '#' || *k == ';') continue;
        for (v = k; *v && *v != '='; ++v) {}
        if (!*v) continue;
        *v++ = 0;
        if (web_strieq(k, "HOME") && *v) web_strcpy(home_url, v, sizeof home_url);
        else if (web_strieq(k, "START") && *v) web_strcpy(start_urls, v, sizeof start_urls);
        else if (web_strieq(k, "CSS")) css_on = *v != '0';
        else if (web_strieq(k, "HTTPS")) https_mode = web_strieq(v, "direct") ? 1 : web_strieq(v, "proxy") ? 2 : 0;
        else if (web_strieq(k, "IMAGES")) images_cfg = web_strieq(v, "on") || *v == '1' ? 1 : web_strieq(v, "off") || *v == '0' ? 0 : -1;
        else if (web_strieq(k, "PROXY") && *v) {
            for (i = 0; v[i] && v[i] != ':' && i + 1u < sizeof proxy_host; ++i) proxy_host[i] = v[i];
            proxy_host[i] = 0; proxy_port = 8080;
            if (v[i] == ':') { uint32_t n = 0; const char *q = v + i + 1; while (*q >= '0' && *q <= '9') n = n * 10u + (uint32_t)(*q++ - '0'); if (n && n < 65536u) proxy_port = (uint16_t)n; }
        }
    }
}

/* --- pages ------------------------------------------------------------------------------ */
static tab_t *T(void) { return &tabs[cur]; }
static int page_h(void) { return H - PAGE_Y - STAT_H; }
static int page_w(void) { return W - SB_W; }
static void clamp_scroll(tab_t *t)
{
    int32_t m = t->page.height - page_h();
    if (m < 0) m = 0;
    if (t->scroll > m) t->scroll = m;
    if (t->scroll < 0) t->scroll = 0;
}
static void show_html(tab_t *t, const char *html, int keep_scroll)
{
    uint32_t n = web_strlen(html);
    if (n > t->src_cap) n = t->src_cap;
    web_memcpy(t->src, html, n); t->src_len = n;
    t->page.imgtab = 0; t->page.nimgtab = 0; t->page.maximgtab = 0;
    web_layout(&t->page, t->src, n, (int16_t)page_w(), "utf-8", 0, 0, 0);
    t->css_len = 0; t->charset[0] = 0; t->plain = 0;
    if (!keep_scroll) t->scroll = 0;
    clamp_scroll(t); dirty = 1;
}
static void html_escape_cat(char *o, uint32_t cap, const char *s)
{
    char one[2] = {0, 0};
    while (*s) {
        if (*s == '<') cat(o, cap, "&lt;"); else if (*s == '>') cat(o, cap, "&gt;"); else if (*s == '&') cat(o, cap, "&amp;");
        else { one[0] = *s; cat(o, cap, one); }
        ++s;
    }
}
static void error_page(tab_t *t, const char *what, const char *detail)
{
    static char h[3072];
    h[0] = 0;
    cat(h, sizeof h, "<html><head><title>B\xc5\x82\xc4\x85" "d</title></head><body><h2>Nie mo\xc5\xbcna otworzy\xc4\x87 strony</h2><p><b>");
    html_escape_cat(h, sizeof h, what);
    cat(h, sizeof h, "</b><p>");
    html_escape_cat(h, sizeof h, t->url);
    if (detail) { cat(h, sizeof h, "<p>"); cat(h, sizeof h, detail); }
    cat(h, sizeof h, "<hr><p><a href=\"about:start\">Strona startowa</a></body></html>");
    show_html(t, h, 0);
}
static void start_page(tab_t *t)
{
    static char h[6144];
    h[0] = 0;
    cat(h, sizeof h,
        "<html><head><title>WebATOS</title></head><body>"
        "<h1>WebATOS 0.4</h1><p>Przegl\xc4\x85" "darka WWW dla ATOS: HTML, CSS, tabele, obrazki, karty, HTTPS.</p>"
        "<h3>Strony dla starszych komputer\xc3\xb3w</h3><ul>"
        "<li><a href=\"http://frogfind.com/\">FrogFind</a> - wyszukiwarka, strony uproszczone do tekstu"
        "<li><a href=\"http://68k.news/\">68k.news</a> - wiadomo\xc5\x9b" "ci w prostym HTML"
        "<li><a href=\"http://info.cern.ch/hypertext/WWW/TheProject.html\">info.cern.ch</a> - pierwsza strona WWW (1991)"
        "<li><a href=\"http://textfiles.com/\">textfiles.com</a></ul>");
    cat(h, sizeof h, "<h3>Po\xc5\x82\xc4\x85" "czenie</h3><p>");
    if (tls_ready) cat(h, sizeof h, "HTTPS: <b>bezpo\xc5\x9brednio z Atari</b> (TLS 1.0-1.2, BearSSL, certyfikaty z <code>\\SYSTEM\\WEB\\CACERTS.BIN</code>). "
                                   "Pierwsze po\xc5\x82\xc4\x85" "czenie z serwerem trwa na 68030 kilka sekund, nast\xc4\x99pne s\xc4\x85 wznawiane szybko. ");
    else cat(h, sizeof h, "Brak <code>\\SYSTEM\\WEB\\CACERTS.BIN</code>: HTTPS tylko przez proxy. ");
    cat(h, sizeof h, time_known == 1 ? "Zegar Atari: daty certyfikat\xc3\xb3w s\xc4\x85 sprawdzane. " :
                     "Bez zegara: daty certyfikat\xc3\xb3w sprawdzane wed\xc5\x82ug nag\xc5\x82\xc3\xb3wka Date pierwszego serwera (albo wcale). ");
    if (proxy_host[0]) {
        cat(h, sizeof h, "<p>Proxy: <b>"); html_escape_cat(h, sizeof h, proxy_host); cat(h, sizeof h, ":"); catn(h, sizeof h, proxy_port);
        cat(h, sizeof h, https_mode == 1 ? "</b> - tylko dla http://, https:// bezpo\xc5\x9brednio." : "</b> - strony https:// przez proxy (szybciej na 68030; HTTPS=direct w WEB.CFG zmienia).");
    } else if (!tls_ready) cat(h, sizeof h, "Uruchom na PC/Mac <code>tools/atos_web_proxy.py</code> i wpisz w <code>\\SYSTEM\\WEB.CFG</code> lini\xc4\x99 "
                            "<code>PROXY=adres-PC:8080</code>.");
    cat(h, sizeof h, "<p>Strony tylko z TLS 1.3 wymagaj\xc4\x85 proxy.");
    cat(h, sizeof h, "<h3>Klawisze</h3><table>"
        "<tr><td><b>Ctrl+T</b><td>nowa karta<tr><td><b>Ctrl+W</b><td>zamknij kart\xc4\x99"
        "<tr><td><b>Ctrl+Tab</b><td>nast\xc4\x99pna karta<tr><td><b>Ctrl+L, F6</b><td>pasek adresu"
        "<tr><td><b>F5, Ctrl+R</b><td>od\xc5\x9bwie\xc5\xbc<tr><td><b>Esc</b><td>zatrzymaj"
        "<tr><td><b>Backspace, Alt+\xe2\x86\x90</b><td>wstecz<tr><td><b>Alt+\xe2\x86\x92</b><td>dalej"
        "<tr><td><b>\xe2\x86\x91 \xe2\x86\x93</b><td>przewijanie, z Shift lub Spacja - o stron\xc4\x99"
        "<tr><td><b>prawy przycisk</b><td>link w nowej karcie<tr><td><b>Help</b><td>ta strona</table>"
        "</body></html>");
    show_html(t, h, 0);
}

/* --- history --------------------------------------------------------------------------- */
static void hist_push(tab_t *t, const char *url)
{
    unsigned i;
    if (t->nhist && web_strieq(t->hist[t->hpos], url)) return;
    if (t->nhist) t->nhist = (uint8_t)(t->hpos + 1u);     /* forward entries go */
    if (t->nhist >= HIST) { for (i = 1; i < HIST; ++i) web_strcpy(t->hist[i - 1u], t->hist[i], HURL); t->nhist = HIST - 1u; }
    web_strcpy(t->hist[t->nhist], url, HURL);
    t->hpos = t->nhist++;
}

/* --- loader (one download at a time) --------------------------------------------------- */
enum { L_IDLE, L_DNS, L_CONNECT, L_SEND, L_RECV, L_TLS };
static struct {
    int state, tab, redirects, from_hist, kind;   /* kind 1: a stylesheet of the page, 2: an image */
    int via, tls, peer_closed;                    /* through the proxy; TLS on the Atari */
    int retried;                                  /* one automatic reconnection (TLS, see ld_retry) */
    unsigned img;
    wurl_t url;
    char text[URL_MAX];
    uint32_t ip; int32_t h;
    uint32_t t0, last;
    char req[URL_MAX + 512]; uint32_t req_len, req_sent;
    whttp_t http;
} ld;
static void ld_say(const char *a, const char *b);
static uint8_t rxbuf[4096];
static int via_proxy(const wurl_t *u) { return proxy_host[0] && !(u->https && https_mode == 1 && tls_ready); }
static int reachable(const wurl_t *u) { return !u->https || via_proxy(u) || (tls_ready && https_mode != 2); }
/* ld.url and ld.text are set: build the request and start with DNS */
static void ld_go2(uint8_t *body, uint32_t cap);
static void ld_go(uint8_t *body, uint32_t cap) { ld.retried = 0; ld_go2(body, cap); }
static void ld_go2(uint8_t *body, uint32_t cap)
{
    ld.via = via_proxy(&ld.url);
    ld.tls = ld.url.https && !ld.via;
    ld.peer_closed = 0;
    ld.req_len = whttp_request(ld.req, sizeof ld.req, &ld.url, ld.via);
    ld.req_sent = 0;
    whttp_init(&ld.http, body, cap);
    ld.t0 = ld.last = hires(); ld.h = 0;
    ld.state = L_DNS;
}
static void ld_close(void)
{
    if (ld.h > 0) (void)gui_call(ATOS_CALL_NET, ATOS_NET_CLOSE, (uint32_t)ld.h, 0, 0);
    ld.h = 0; ld.state = L_IDLE;
}
static void css_continue(unsigned tabi);
static void ld_fail(const char *what, const char *detail)
{
    tab_t *t = &tabs[ld.tab];
    ld_close();
    if (ld.kind == 2) { if (ld.img < t->page.nimgtab) t->imgtab[ld.img].state = WIS_FAIL; dirty = 1; return; }
    if (ld.kind) { css_continue((unsigned)ld.tab); return; }
    web_strcpy(t->url, ld.text, sizeof t->url);
    if (ld.tab == (int)cur && !addr_focus) web_strcpy(addr, t->url, sizeof addr);
    error_page(t, what, detail);
    ld_say(what, 0);
}
static void navigate(unsigned tabi, const char *url, int from_hist);
static void ld_start(unsigned tabi, const char *text, int from_hist)
{
    tab_t *t = &tabs[tabi];
    if (ld.state != L_IDLE) {
        /* an image download that is cut off goes back to the queue */
        if (ld.kind == 2 && ld.img < tabs[ld.tab].page.nimgtab && tabs[ld.tab].imgtab[ld.img].state == WIS_LOADING)
            tabs[ld.tab].imgtab[ld.img].state = WIS_QUEUED;
        ld_close();
    }
    web_strcpy(ld.text, text, sizeof ld.text);
    ld.tab = (int)tabi; ld.from_hist = from_hist; ld.kind = 0;
    if (!wurl_parse(&ld.url, text)) { ld_fail("Nieznany adres", "Obs\xc5\x82ugiwane s\xc4\x85 adresy http:// i https://."); return; }
    wurl_format(&ld.url, ld.text, sizeof ld.text);
    web_strcpy(t->url, ld.text, sizeof t->url);
    if (tabi == cur && !addr_focus) web_strcpy(addr, t->url, sizeof addr);
    if (!reachable(&ld.url)) {
        ld_fail("Ta strona u\xc5\xbcywa HTTPS (szyfrowanie)",
                "Brak pliku <code>\\SYSTEM\\WEB\\CACERTS.BIN</code> (certyfikaty urz\xc4\x99" "d\xc3\xb3w) albo HTTPS=proxy bez proxy. "
                "Mo\xc5\xbcna te\xc5\xbc u\xc5\xbcy\xc4\x87 proxy: <code>tools/atos_web_proxy.py</code> na PC/Mac i "
                "<code>PROXY=adres-PC:8080</code> w <code>\\SYSTEM\\WEB.CFG</code>.");
        return;
    }
    ld_go(t->src, t->src_cap);
    ld_say("Szukam ", ld.via ? proxy_host : ld.url.host);
}
static void relayout(tab_t *t, int keep_scroll)
{
    unsigned k;
    t->page.imgtab = t->imgtab; t->page.maximgtab = WEB_IMG_MAX; t->page.img_on = (uint8_t)images_on;
    web_layout(&t->page, t->src, t->src_len, (int16_t)page_w(), t->charset[0] ? t->charset : 0, t->plain,
               t->css_len ? (const char *)t->css : 0, t->css_len);
    if (!keep_scroll) t->scroll = 0;
    clamp_scroll(t); dirty = 1;
    t->img_relayout = 0;
    if (images_on) for (k = 0; k < t->page.nimgtab; ++k) if (t->imgtab[k].state == WIS_IDLE) t->imgtab[k].state = WIS_QUEUED;
}
/* fetch the next <link rel=stylesheet> of the page in the tab, or lay out with them */
static void css_continue(unsigned tabi)
{
    tab_t *t = &tabs[tabi];
    while (t->css_next < t->page.ncss) {
        const char *href = t->page.str + t->page.css[t->css_next++];
        static char full[URL_MAX];
        wurl_resolve(t->page.base[0] ? t->page.base : t->url, href, full, sizeof full);
        if (t->css_cap - t->css_len < 2048u) break;
        if (!wurl_parse(&ld.url, full) || !reachable(&ld.url)) continue;
        web_strcpy(ld.text, full, sizeof ld.text);
        ld.tab = (int)tabi; ld.kind = 1; ld.redirects = 0;
        ld_go(t->css + t->css_len, t->css_cap - t->css_len - 1u);
        {   char m[48]; m[0] = 0; cat(m, sizeof m, "Pobieram style "); catn(m, sizeof m, t->css_next); cat(m, sizeof m, "/"); catn(m, sizeof m, t->page.ncss);
            ld_say(m, 0); }
        return;
    }
    t->css_next = 0xff;
    if (t->css_len) {
        relayout(t, 1);
        ld_say("Gotowe (ze stylami CSS)", 0);
    }
}
/* --- images --------------------------------------------------------------------- */
static const wimgreq_t *img_req(tab_t *t, uint32_t hash)
{ unsigned k; for (k = 0; k < t->page.nimgs; ++k) if (t->page.imgs[k].hash == hash) return &t->page.imgs[k]; return 0; }
static void img_done(tab_t *t, whttp_t *h)
{
    wimgref_t *r;
    const wimgreq_t *q;
    int w, h2, type, aw = -1, ah = -1, maxw = page_w() - 24;
    if (ld.img >= t->page.nimgtab) return;
    r = &t->imgtab[ld.img];
    r->state = WIS_FAIL;
    dirty = 1;
    if (h->status >= 300 || h->gzip || h->overflow) return;
    type = wimg_probe(h->body, h->body_len, &w, &h2);
    if (type != WIMG_GIF && type != WIMG_PNG && type != WIMG_JPEG) return;
    q = img_req(t, r->hash);
    if (q) { aw = q->w; ah = q->h; }
    if (aw > 0 && ah > 0) { w = aw; h2 = ah; }
    else if (aw > 0) { h2 = (int)((int32_t)h2 * aw / w); w = aw; }
    else if (ah > 0) { w = (int)((int32_t)w * ah / h2); h2 = ah; }
    if (w > maxw) { h2 = (int)((int32_t)h2 * maxw / w); w = maxw; }
    if (h2 > 4000) h2 = 4000;
    if (w < 1) w = 1;
    if (h2 < 1) h2 = 1;
    /* not enough room left for this tab's images: make it smaller */
    while ((uint32_t)w * (uint32_t)h2 > t->ipool_cap - t->ipool_used && w > 16 && h2 > 16) { w = w * 3 / 4; h2 = h2 * 3 / 4; }
    if ((uint32_t)w * (uint32_t)h2 > t->ipool_cap - t->ipool_used) return;
    r->pix = t->ipool + t->ipool_used;
    if (!wimg_decode(h->body, h->body_len, r->pix, w, h2, real_white, img_scratch, img_scratch_cap)) return;
    t->ipool_used += ((uint32_t)w * (uint32_t)h2 + 3u) & ~3u;
    r->w = (uint16_t)w; r->h = (uint16_t)h2; r->state = WIS_OK;
    if (!(aw > 0 && ah > 0)) { if (!t->img_relayout) t->img_relayout_at = hires(); t->img_relayout = 1; }
    else t->img_relayout = t->img_relayout ? t->img_relayout : 2;      /* same size: a fresh layout only to show it */
}
/* start the next queued image of the tab; 1 if one was started */
static int img_next(unsigned tabi)
{
    tab_t *t = &tabs[tabi];
    unsigned k;
    for (k = 0; k < t->page.nimgtab; ++k) if (t->imgtab[k].state == WIS_QUEUED) {
        const wimgreq_t *q = img_req(t, t->imgtab[k].hash);
        static char full[URL_MAX];
        if (!q) { t->imgtab[k].state = WIS_FAIL; continue; }
        wurl_resolve(t->page.base[0] ? t->page.base : t->url, t->page.str + q->src, full, sizeof full);
        if (!wurl_parse(&ld.url, full) || !reachable(&ld.url)) { t->imgtab[k].state = WIS_FAIL; continue; }
        t->imgtab[k].state = WIS_LOADING;
        web_strcpy(ld.text, full, sizeof ld.text);
        ld.tab = (int)tabi; ld.kind = 2; ld.img = k; ld.redirects = 0;
        ld_go(img_buf, img_buf_cap);
        {   unsigned done = 0, all = 0, j; char m[48];
            for (j = 0; j < t->page.nimgtab; ++j) { if (t->imgtab[j].state != WIS_IDLE) ++all; if (t->imgtab[j].state == WIS_OK || t->imgtab[j].state == WIS_FAIL) ++done; }
            m[0] = 0; cat(m, sizeof m, "Obrazki: "); catn(m, sizeof m, done + 1u); cat(m, sizeof m, " z "); catn(m, sizeof m, all);
            if (tabi == cur) say(m, 0); }
        return 1;
    }
    return 0;
}
/* "Thu, 31 Dec 2026 21:00:00 GMT" -> the TLS clock (when the Atari has no clock) */
static void set_time_from_date(const char *d)
{
    static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int day = 0, m = 0, y = 0, hh = 0, mm = 0, ss = 0, k;
    while (*d && !(*d >= '0' && *d <= '9')) ++d;
    while (*d >= '0' && *d <= '9') day = day * 10 + (*d++ - '0');
    while (*d == ' ') ++d;
    for (k = 0; k < 12; ++k) if (web_strnieq(d, mon + 3 * k, 3)) { m = k + 1; break; }
    while (*d && *d != ' ') ++d;
    while (*d == ' ') ++d;
    while (*d >= '0' && *d <= '9') y = y * 10 + (*d++ - '0');
    while (*d == ' ') ++d;
    while (*d >= '0' && *d <= '9') hh = hh * 10 + (*d++ - '0');
    if (*d == ':') ++d;
    while (*d >= '0' && *d <= '9') mm = mm * 10 + (*d++ - '0');
    if (*d == ':') ++d;
    while (*d >= '0' && *d <= '9') ss = ss * 10 + (*d++ - '0');
    if (y < 2024 || !m || !day) return;
    wtls_time(wtls_days(y, m, day), (uint32_t)(hh * 3600 + mm * 60 + ss));
    time_known = 2;
}
static void ld_done(void)
{
    tab_t *t = &tabs[ld.tab];
    whttp_t *h = &ld.http;
    ld_close();
    if (time_known != 1 && h->date[0]) set_time_from_date(h->date);
    if (h->status >= 300 && h->status < 400 && h->location[0] && ld.redirects < 8) {
        char next[URL_MAX];
        wurl_resolve(ld.text, h->location, next, sizeof next);
        ++ld.redirects;
        if (ld.kind) {           /* a stylesheet or an image moved: follow it */
            if (wurl_parse(&ld.url, next) && reachable(&ld.url)) {
                web_strcpy(ld.text, next, sizeof ld.text);
                if (ld.kind == 2) ld_go(img_buf, img_buf_cap);
                else ld_go(t->css + t->css_len, t->css_cap - t->css_len - 1u);
            } else if (ld.kind == 2) { if (ld.img < t->page.nimgtab) t->imgtab[ld.img].state = WIS_FAIL; }
            else css_continue((unsigned)ld.tab);
            return;
        }
        ld_start((unsigned)ld.tab, next, ld.from_hist);
        return;
    }
    if (ld.kind == 2) { img_done(t, h); return; }
    if (ld.kind) {
        if (h->status < 300 && !h->gzip && h->body_len) { t->css_len += h->body_len; t->css[t->css_len++] = '\n'; }
        css_continue((unsigned)ld.tab);
        return;
    }
    if (h->final_url[0]) web_strcpy(ld.text, h->final_url, sizeof ld.text);
    web_strcpy(t->url, ld.text, sizeof t->url);
    if (ld.tab == (int)cur && !addr_focus) web_strcpy(addr, t->url, sizeof addr);
    if (!ld.from_hist) hist_push(t, t->url);
    web_strcpy(t->ctype, h->content_type, sizeof t->ctype);
    t->src_len = h->body_len;
    if (h->gzip) { error_page(t, "Serwer przys\xc5\x82" "a\xc5\x82 dane spakowane (gzip)", 0); ld_say("Gzip", 0); return; }
    web_strcpy(t->charset, h->charset, sizeof t->charset);
    t->css_len = 0; t->css_next = 0;
    t->page.nimgtab = 0; t->ipool_used = 0; t->img_relayout = 0;
    if (!h->content_type[0] || web_strnieq(h->content_type, "text/html", 9) || web_strnieq(h->content_type, "application/xhtml", 17)) {
        t->plain = 0; relayout(t, 0);
    } else if (web_strnieq(h->content_type, "text/", 5)) {
        t->plain = 1; relayout(t, 0);
    } else {
        static char m[512];
        m[0] = 0; cat(m, sizeof m, "Plik typu <b>"); html_escape_cat(m, sizeof m, h->content_type);
        cat(m, sizeof m, "</b>, "); catn(m, sizeof m, h->got / 1024u); cat(m, sizeof m, " KB - WebATOS pokazuje na razie tylko strony i tekst.");
        error_page(t, "To nie jest strona", m);
        ld_say("Gotowe", 0);
        return;
    }
    t->scroll = 0; clamp_scroll(t);
    {   char s[80]; s[0] = 0;
        if (h->status >= 400) { cat(s, sizeof s, "HTTP "); catn(s, sizeof s, h->status); cat(s, sizeof s, " - "); }
        cat(s, sizeof s, "Gotowe: "); catn(s, sizeof s, h->got < 1024u ? h->got : h->got / 1024u); cat(s, sizeof s, h->got < 1024u ? " B" : " KB");
        {   uint32_t tenths = (hires() - ld.t0) * 10u / HZ;
            cat(s, sizeof s, ", "); catn(s, sizeof s, tenths / 10u); cat(s, sizeof s, ".");
            catn(s, sizeof s, tenths % 10u); cat(s, sizeof s, " s"); }
        if (h->overflow) cat(s, sizeof s, " (strona przyci\xc4\x99ta)");
        if (ld.tls) { cat(s, sizeof s, ", "); cat(s, sizeof s, wtls_cipher()); if (wtls_resumed()) cat(s, sizeof s, " (wznowione)"); }
        if (t->page.truncated) cat(s, sizeof s, " (za du\xc5\xbc" "a)");
        ld_say(s, 0);
    }
    dirty = 1;
    if (css_on && t->page.ncss && !t->plain) css_continue((unsigned)ld.tab);
    else t->css_next = 0xff;
}
static void ld_progress(void)
{
    char s[64]; s[0] = 0; cat(s, sizeof s, "Pobieram: "); catn(s, sizeof s, ld.http.got / 1024u); cat(s, sizeof s, " KB");
    if (ld.http.has_len && ld.http.content_len) { cat(s, sizeof s, " z "); catn(s, sizeof s, ld.http.content_len / 1024u); cat(s, sizeof s, " KB"); }
    if (ld.tls) cat(s, sizeof s, " (TLS)");
    if (web_strlen(s) != web_strlen(status) || s[10] != status[10]) ld_say(s, 0); else if (ld.tab == (int)cur) web_strcpy(status, s, sizeof status);
}
static int32_t tls_send(void *b, uint32_t n)
{ int32_t r = gui_call(ATOS_CALL_NET, ATOS_NET_SEND, (uint32_t)ld.h, b, (void *)(uintptr_t)n); return r < 0 ? -1 : r; }
static int32_t tls_recv(void *b, uint32_t n)
{
    int32_t r = gui_call(ATOS_CALL_NET, ATOS_NET_RECV, (uint32_t)ld.h, b, (void *)(uintptr_t)(n > 8192u ? 8192u : n));
    if (r < 0) return -1;
    if (!r) {
        int s = gui_call(ATOS_CALL_NET, ATOS_NET_STATE, (uint32_t)ld.h, 0, 0);
        if (s == 3 || s <= 0) {          /* closed - but the last bytes may have just come in */
            r = gui_call(ATOS_CALL_NET, ATOS_NET_RECV, (uint32_t)ld.h, b, (void *)(uintptr_t)(n > 8192u ? 8192u : n));
            if (r <= 0) { ld.peer_closed = 1; return 0; }
        }
    }
    if (r > 0) ent_add((uint32_t)r);
    return r;
}
static void tls_in(const uint8_t *d, uint32_t n) { whttp_feed(&ld.http, d, n); ld.last = hires(); }
static void draw_all(void);
/* A 68030 needs ~10 s to check a certificate chain; some servers (Cloudflare)
   close the connection meanwhile.  The check is finished anyway and the session
   kept, so one new connection resumes it (or finds the signatures in the cache)
   and is quick. */
static int ld_retry(void)
{
    if (ld.retried || !wtls_verified() || ld.http.got || ld.http.hdr_len) return 0;
    if (ld.h > 0) (void)gui_call(ATOS_CALL_NET, ATOS_NET_CLOSE, (uint32_t)ld.h, 0, 0);
    ld.h = 0;
    ld_go2(ld.http.body, ld.http.body_cap);
    ld.retried = 1;
    ld_say("Certyfikat sprawdzony, ponawiam po\xc5\x82\xc4\x85" "czenie: ", ld.url.host);
    return 1;
}
static void tls_diag(char *m, unsigned cap)
{
    uint32_t dg[4]; wtls_debug(dg);
    cat(m, cap, " [TLS: wywo\xc5\x82" "a\xc5\x84 "); catn(m, cap, dg[0]); cat(m, cap, ", stan ");
    catn(m, cap, dg[1]); cat(m, cap, ", przyj\xc4\x99to "); catn(m, cap, dg[2]); cat(m, cap, " B, wys\xc5\x82" "ano ");
    catn(m, cap, dg[3]); cat(m, cap, " B, czas "); catn(m, cap, (hires() - ld.t0) / (HZ / 10u));
    cat(m, cap, "/10 s, najd\xc5\x82u\xc5\xbcsze obliczenie "); catn(m, cap, tls_max / (HZ / 100u)); cat(m, cap, "/100 s]");
    {   uint32_t p[16]; static const char *nm[5] = { " EC mul ", " mulgen ", " muladd ", " ECDSA ", " RSA " }; unsigned i;
        wtls_profile(p); cat(m, cap, " [czasy w 1/100 s:");
        for (i = 0; i < 5u; ++i) { cat(m, cap, nm[i]); catn(m, cap, p[2 * i]); cat(m, cap, "x="); catn(m, cap, p[2 * i + 1] / (HZ / 100u)); }
        cat(m, cap, " (P-384 "); catn(m, cap, p[12]); cat(m, cap, "x="); catn(m, cap, p[13] / (HZ / 100u)); cat(m, cap, "), krzywe "); catn(m, cap, p[10]); cat(m, cap, ", RSA "); catn(m, cap, p[11]); cat(m, cap, " bit, cpu "); catn(m, cap, (uint32_t)wtls_cpu()); cat(m, cap, ", asm "); catn(m, cap, (uint32_t)ecv_row_kind);
        cat(m, cap, ", uzgodnienie po "); catn(m, cap, p[15] / (HZ / 100u)); cat(m, cap, ", \xc5\x82" "a\xc5\x84" "cuch "); catn(m, cap, p[14] / (HZ / 100u)); cat(m, cap, "]"); }
}
static void ld_poll(void)
{
    uint32_t now = hires();
    int32_t r;
    switch (ld.state) {
    case L_DNS: {
        uint32_t ip = 0;
        r = gui_call(ATOS_CALL_NET, ATOS_NET_DNS, 0, ld.via ? proxy_host : ld.url.host, &ip);
        if (r == -100) { ld_fail("Brak sieci", "Nie ma karty sieciowej (NetUSBee) albo NET.SYS si\xc4\x99 nie za\xc5\x82" "adowa\xc5\x82."); return; }
        if (r < 0) { ld_fail("Nie znaleziono serwera", "DNS nie zna tej nazwy."); return; }
        if (r == 0) { if (now - ld.t0 > 12u * HZ) ld_fail("Nie znaleziono serwera", "DNS nie odpowiada."); return; }
        ld.ip = ip;
        ld.h = gui_call(ATOS_CALL_NET, ATOS_NET_OPEN, ld.via ? proxy_port : ld.url.port, 0, (void *)(uintptr_t)ip);
        if (ld.h <= 0) { ld.h = 0; ld_fail("Nie mo\xc5\xbcna nawi\xc4\x85za\xc4\x87 po\xc5\x82\xc4\x85" "czenia", "Brak wolnych po\xc5\x82\xc4\x85" "cze\xc5\x84 TCP."); return; }
        ld.state = L_CONNECT; ld.last = now;
        ld_say("\xc5\x81\xc4\x85" "cz\xc4\x99 z ", ld.via ? proxy_host : ld.url.host);
        return; }
    case L_CONNECT:
        r = gui_call(ATOS_CALL_NET, ATOS_NET_STATE, (uint32_t)ld.h, 0, 0);
        if (r == 2) {
            ld.last = now;
            if (ld.tls) {
                uint32_t seed[40]; unsigned k;
                for (k = 0; k < 32u; ++k) seed[k] = ent[k];
                seed[32] = hires(); seed[33] = ld.ip; seed[34] = (uint32_t)(uintptr_t)&seed; seed[35] = my_pid;
                seed[36] = ld.t0; seed[37] = ld.url.port; seed[38] = ent_i; seed[39] = now;
                if (wtls_start(ld.url.host, seed, sizeof seed) < 0) { ld_fail("TLS", wtls_error_text(wtls_error())); return; }
                ld_say("Szyfrowanie TLS z ", ld.url.host);
                draw_all();               /* the key exchange can take seconds on a 68030 */
                ld.state = L_TLS;
            } else ld.state = L_SEND;
            return;
        }
        if (r < 0 || r == 0 || r == 3) { ld_fail("Serwer nie przyjmuje po\xc5\x82\xc4\x85" "czenia", 0); return; }
        if (now - ld.last > 20u * HZ) ld_fail("Serwer nie odpowiada", "Up\xc5\x82yn\xc4\x85\xc5\x82 czas oczekiwania na po\xc5\x82\xc4\x85" "czenie.");
        return;
    case L_SEND:
        r = gui_call(ATOS_CALL_NET, ATOS_NET_SEND, (uint32_t)ld.h, ld.req + ld.req_sent, (void *)(uintptr_t)(ld.req_len - ld.req_sent));
        if (r < 0) { ld_fail("Po\xc5\x82\xc4\x85" "czenie zerwane", 0); return; }
        ld.req_sent += (uint32_t)r;
        if (ld.req_sent >= ld.req_len) { ld.state = L_RECV; ld.last = now; ld_say("Czekam na odpowied\xc5\xba...", 0); }
        return;
    case L_RECV: {
        unsigned rounds;
        for (rounds = 0; rounds < 16u; ++rounds) {
            r = gui_call(ATOS_CALL_NET, ATOS_NET_RECV, (uint32_t)ld.h, rxbuf, (void *)(uintptr_t)sizeof rxbuf);
            if (r <= 0) break;
            whttp_feed(&ld.http, rxbuf, (uint32_t)r);
            ld.last = now;
            if (ld.http.state >= 2u) break;
        }
        if (ld.http.state == 3u) { ld_fail("Niezrozumia\xc5\x82" "a odpowied\xc5\xba serwera", 0); return; }
        if (ld.http.state == 2u) { ld_done(); return; }
        if (r == 0) {
            int s = gui_call(ATOS_CALL_NET, ATOS_NET_STATE, (uint32_t)ld.h, 0, 0);
            if (s == 3 || s == 0 || s < 0) {          /* server closed: the body ends here */
                /* data and the close may have arrived after the last RECV:
                   empty the buffer first, or the end of the body is lost */
                while (ld.http.state < 2u) {
                    r = gui_call(ATOS_CALL_NET, ATOS_NET_RECV, (uint32_t)ld.h, rxbuf, (void *)(uintptr_t)sizeof rxbuf);
                    if (r <= 0) break;
                    whttp_feed(&ld.http, rxbuf, (uint32_t)r);
                }
                if (ld.http.state == 3u) { ld_fail("Niezrozumia\xc5\x82" "a odpowied\xc5\xba serwera", 0); return; }
                whttp_eof(&ld.http);
                if (ld.http.state == 2u) ld_done(); else ld_fail("Po\xc5\x82\xc4\x85" "czenie zerwane", 0);
                return;
            }
        } else if (r < 0) { ld_fail("Po\xc5\x82\xc4\x85" "czenie zerwane", 0); return; }
        if (now - ld.last > 30u * HZ) { ld_fail("Serwer nie odpowiada", 0); return; }
        ld_progress();
        return; }
    case L_TLS: {
        unsigned rounds; int r2 = 0;
        for (rounds = 0; rounds < 32u; ++rounds) {
            uint32_t t1 = hires();
            r2 = wtls_pump(tls_send, tls_recv, (const uint8_t *)ld.req, ld.req_len, &ld.req_sent, tls_in, ld.peer_closed);
            if (hires() - t1 > tls_max) tls_max = hires() - t1;
            if (r2 == 1) ld.last = hires();          /* local computation counts as progress */
            if (r2 < 0 || r2 == 2 || ld.http.state >= 2u || !r2) break;
        }
        if (ld.http.state == 3u) { ld_fail("Niezrozumia\xc5\x82" "a odpowied\xc5\xba serwera", 0); return; }
        if (ld.http.state == 2u) { ld_done(); return; }
        if (r2 < 0 && ld_retry()) return;
        if (r2 < 0) {
            static char m[512];
            m[0] = 0; cat(m, sizeof m, wtls_error_text(wtls_error()));
            if (wtls_error() > 0) { cat(m, sizeof m, " (kod "); catn(m, sizeof m, (uint32_t)wtls_error()); cat(m, sizeof m, ")"); }
            tls_diag(m, sizeof m);
            if (!wtls_handshake_done() && proxy_host[0] == 0)
                cat(m, sizeof m, " Strona mo\xc5\xbc" "e by\xc4\x87 dost\xc4\x99pna przez proxy (tools/atos_web_proxy.py).");
            ld_fail("Nie uda\xc5\x82o si\xc4\x99 nawi\xc4\x85za\xc4\x87 bezpiecznego po\xc5\x82\xc4\x85" "czenia", m);
            return;
        }
        if (r2 == 2) { whttp_eof(&ld.http); if (ld.http.state == 2u) { ld_done(); return; }
            if (ld_retry()) return;
            {   static char m3[512]; m3[0] = 0; cat(m3, sizeof m3, "Serwer zamkn\xc4\x85\xc5\x82 po\xc5\x82\xc4\x85" "czenie przed odpowiedzi\xc4\x85."); tls_diag(m3, sizeof m3);
                ld_fail("Po\xc5\x82\xc4\x85" "czenie zerwane", m3); }
            return; }
        if (hires() - ld.last > 30u * HZ) {     /* ld.last may be newer than "now" after a long step */
            static char m2[512]; m2[0] = 0; cat(m2, sizeof m2, "Brak danych przez 30 s."); tls_diag(m2, sizeof m2);
            ld_fail("Serwer nie odpowiada", m2); return; }
        if (wtls_handshake_done()) ld_progress();
        return; }
    default: return;
    }
}
/* loader messages only for the tab on screen */
static void ld_say(const char *a, const char *b) { if (ld.tab == (int)cur) say(a, b); else dirty = 1; }
static void navigate(unsigned tabi, const char *url, int from_hist)
{
    tab_t *t = &tabs[tabi];
    ld.redirects = 0;
    if (web_strnieq(url, "about:", 6)) {
        if (ld.state != L_IDLE && ld.tab == (int)tabi) ld_close();
        web_strcpy(t->url, "about:start", sizeof t->url);
        if (!from_hist) hist_push(t, t->url);
        start_page(t);
        if (tabi == cur) { web_strcpy(addr, t->url, sizeof addr); addr_focus = 0; }
        say("", 0);
        return;
    }
    if (web_strnieq(url, "mailto:", 7) || web_strnieq(url, "tel:", 4) || web_strnieq(url, "javascript:", 11)) { say("Tego linku WebATOS nie otworzy: ", url); return; }
    ld_start(tabi, url, from_hist);
}

/* --- tabs ------------------------------------------------------------------------------- */
static int tab_new_ex(const char *url, int later)
{
    unsigned i;
    for (i = 0; i < ntabs_max && tabs[i].used; ++i) {}
    if (i == ntabs_max) { say("Nie ma miejsca na kolejn\xc4\x85 kart\xc4\x99", 0); return -1; }
    {   tab_t *t = &tabs[i];
        t->used = 1; t->nhist = 0; t->hpos = 0; t->scroll = 0; t->url[0] = 0;
        /* a tab's memory: page source 25 %, stylesheets 10 %, layout 33 %, images the rest */
        t->src = arena + (uint32_t)i * slot_bytes; t->src_cap = (slot_bytes / 4u) & ~3u;
        t->css = t->src + t->src_cap; t->css_cap = (slot_bytes / 10u) & ~3u; t->css_len = 0; t->css_next = 0xff;
        t->pmem = t->css + t->css_cap; t->pmem_bytes = (slot_bytes / 3u) & ~3u;
        t->ipool = t->pmem + t->pmem_bytes; t->ipool_cap = slot_bytes - t->src_cap - t->css_cap - t->pmem_bytes; t->ipool_used = 0;
        t->page.nimgtab = 0;
        web_page_init(&t->page, t->pmem, t->pmem_bytes);
    }
    cur = i;
    if (later) { tabs[i].pending = 1; web_strcpy(tabs[i].url, url, sizeof tabs[i].url); }
    else navigate(i, url, 0);
    dirty = 1;
    return (int)i;
}
static int tab_new(const char *url) { return tab_new_ex(url, 0); }
static unsigned tab_count(void) { unsigned i, n = 0; for (i = 0; i < ntabs_max; ++i) n += tabs[i].used; return n; }
static void tab_select(unsigned i)
{
    if (i >= ntabs_max || !tabs[i].used) return;
    cur = i; addr_focus = 0; web_strcpy(addr, tabs[i].url, sizeof addr); hover_link = 0; dirty = 1;
}
static void tab_close(unsigned i)
{
    unsigned k;
    if (!tabs[i].used) return;
    if (tab_count() == 1u) { quit = 1; return; }
    if (ld.state != L_IDLE && ld.tab == (int)i) ld_close();
    tabs[i].used = 0;
    if (cur == i) {
        for (k = i; k > 0 && !tabs[k].used; --k) {}
        if (!tabs[k].used) for (k = 0; k < ntabs_max && !tabs[k].used; ++k) {}
        tab_select(k);
    }
    dirty = 1;
}
static void tab_next(void)
{
    unsigned k = cur;
    do { k = (k + 1u) % ntabs_max; } while (!tabs[k].used && k != cur);
    tab_select(k);
}

/* --- drawing ------------------------------------------------------------------------------- */
struct tabpos { int x, w; };
static void tab_geometry(struct tabpos *pos)
{
    unsigned i, n = tab_count(); int x = 2, w;
    w = n ? (W - 34) / (int)n : 0;
    if (w > 180) w = 180;
    for (i = 0; i < ntabs_max; ++i) if (tabs[i].used) { pos[i].x = x; pos[i].w = w - 2; x += w; } else pos[i].w = 0;
}
static void draw_button(int x, int y, int w, const char *label, int on)
{
    web_fill(&surf, x, y, w, 22, on ? WC_WHITE : WC_BAR);
    web_frame(&surf, x, y, w, 22, WC_BAR2);
    web_draw_utf8(&surf, x + (w - web_utf8_w(WF_BOLD, label)) / 2, y + 3, WF_BOLD, on ? WC_BLACK : WC_DARK, label, 0);
}
static void draw_all(void)
{
    tab_t *t = T();
    struct tabpos pos[TABS_MAX];
    unsigned i;
    int ax, ph = page_h();
    /* tabs */
    web_fill(&surf, 0, 0, W, TAB_H, WC_BAR2);
    tab_geometry(pos);
    for (i = 0; i < ntabs_max; ++i) if (tabs[i].used) {
        tab_t *k = &tabs[i];
        const char *title = k->page.title[0] ? k->page.title : (k->url[0] ? k->url : "Nowa karta");
        int x = pos[i].x, w = pos[i].w;
        web_fill(&surf, x, 3, w, TAB_H - 3, i == cur ? WC_BAR : WC_TAB);
        web_frame(&surf, x, 3, w, TAB_H - 2, WC_DARK);
        if (i == cur) web_fill(&surf, x + 1, TAB_H - 1, w - 2, 1, WC_BAR);
        if (ld.state != L_IDLE && ld.tab == (int)i) web_fill(&surf, x + 3, 9, 4, 4, WC_ORANGE);
        web_draw_utf8(&surf, x + 9, 6, WF_SMALL, WC_BLACK, title, w - 26);
        web_draw_utf8(&surf, x + w - 14, 5, WF_SMALL, WC_DARK, "\xe2\x9c\x95", 0);
    }
    {   int x = 2; for (i = 0; i < ntabs_max; ++i) if (tabs[i].used) x = pos[i].x + pos[i].w + 2;
        web_fill(&surf, x + 2, 5, 22, 15, WC_TAB); web_frame(&surf, x + 2, 5, 22, 15, WC_DARK);
        web_draw_utf8(&surf, x + 9, 4, WF_BOLD, WC_BLACK, "+", 0); }
    /* toolbar */
    web_fill(&surf, 0, TAB_H, W, TOOL_H, WC_BAR);
    web_fill(&surf, 0, PAGE_Y - 1, W, 1, WC_BAR2);
    draw_button(4, TAB_H + 3, 26, "\xe2\x86\x90", t->nhist && t->hpos > 0);
    draw_button(32, TAB_H + 3, 26, "\xe2\x86\x92", t->hpos + 1u < t->nhist);
    draw_button(60, TAB_H + 3, 26, ld.state != L_IDLE && ld.tab == (int)cur ? "\xe2\x9c\x95" : "\xe2\x86\xbb", 1);
    draw_button(88, TAB_H + 3, 26, "\xe2\x8c\x82", 1);
    draw_button(116, TAB_H + 3, 34, "IMG", images_on);
    ax = 156;
    web_fill(&surf, ax, TAB_H + 3, W - ax - 6, 22, WC_WHITE);
    web_frame(&surf, ax, TAB_H + 3, W - ax - 6, 22, addr_focus ? WC_SEL : WC_BAR2);
    {   const char *show = addr_focus ? addr : t->url;
        int maxw = W - ax - 18, tw = web_utf8_w(WF_NORMAL, show);
        const char *from = show;
        if (addr_focus) {           /* keep the end (cursor) visible */
            while (tw > maxw && *from) { const char *q = from; tw -= web_glyph_adv(WF_NORMAL, web_glyph_of(web_utf8_next(&q))); from = q; }
        }
        if (addr_focus && addr_fresh && addr[0]) web_fill(&surf, ax + 4, TAB_H + 6, web_utf8_w(WF_NORMAL, from), 16, WC_LIGHTBLUE);
        {   int xe = web_draw_utf8(&surf, ax + 5, TAB_H + 6, WF_NORMAL, WC_BLACK, from, addr_focus ? 0 : maxw);
            if (addr_focus) web_fill(&surf, xe + 1, TAB_H + 7, 1, 15, WC_BLACK); }
    }
    /* page + scrollbar */
    web_draw_page(&surf, &t->page, 0, PAGE_Y, page_w(), ph, t->scroll, hover_link);
    web_fill(&surf, W - SB_W, PAGE_Y, SB_W, ph, WC_TAB);
    if (t->page.height > ph) {
        int th = (int)((int32_t)ph * ph / t->page.height), ty;
        if (th < 16) th = 16;
        ty = PAGE_Y + (int)((t->scroll) * (ph - th) / (t->page.height - ph));
        web_fill(&surf, W - SB_W + 2, ty, SB_W - 4, th, drag_sb ? WC_DARK : WC_BAR2);
    }
    /* status */
    web_fill(&surf, 0, H - STAT_H, W, STAT_H, WC_BAR);
    web_fill(&surf, 0, H - STAT_H, W, 1, WC_BAR2);
    {   const char *s = status;
        if (hover_link) { const char *l = web_link(&t->page, (uint16_t)hover_link); static char full[URL_MAX];
            if (l) { wurl_resolve(t->page.base[0] ? t->page.base : t->url, l, full, sizeof full); s = full; } }
        web_draw_utf8(&surf, 6, H - STAT_H + 2, WF_SMALL, WC_BLACK, s, W - 12);
    }
    (void)gui_call(89, (uint32_t)W, (uint32_t)H, fb, 0);
    dirty = 0;
}

/* --- input ------------------------------------------------------------------------------------ */
static void go_addr(void)
{
    char *a = addr;
    while (*a == ' ') ++a;
    if (!*a) return;
    addr_focus = 0;
    /* words with a space and no dot: search with FrogFind */
    {   int dot = 0, spc = 0; const char *q = a;
        for (; *q; ++q) { if (*q == '.' || *q == ':' || *q == '/') dot = 1; if (*q == ' ') spc = 1; }
        if (!dot || spc) {
            static char s[URL_MAX]; s[0] = 0; cat(s, sizeof s, "http://frogfind.com/?q=");
            for (q = a; *q; ++q) { char one[2] = {*q == ' ' ? '+' : *q, 0}; cat(s, sizeof s, one); }
            navigate(cur, s, 0); return;
        }
    }
    navigate(cur, a, 0);
}
static void back(void)
{
    tab_t *t = T();
    if (!t->nhist || !t->hpos) return;
    --t->hpos; navigate(cur, t->hist[t->hpos], 1);
}
static void forward(void)
{
    tab_t *t = T();
    if (t->hpos + 1u >= t->nhist) return;
    ++t->hpos; navigate(cur, t->hist[t->hpos], 1);
}
static void reload(void) { tab_t *t = T(); if (t->url[0]) navigate(cur, t->url, 1); }
static void scroll_by(int32_t d) { tab_t *t = T(); t->scroll += d; clamp_scroll(t); dirty = 1; }
static void open_link(int link, int new_tab)
{
    tab_t *t = T();
    const char *l = web_link(&t->page, (uint16_t)link);
    static char full[URL_MAX];
    if (!l) return;
    wurl_resolve(t->page.base[0] ? t->page.base : t->url, l, full, sizeof full);
    if (new_tab) { unsigned keep = cur; if (tab_new(full) >= 0) tab_select(keep); return; }
    navigate(cur, full, 0);
}
static void toggle_images(void);
static void key(unsigned scan, unsigned ch, unsigned mods)
{
    int ctrl = (mods & 4u) != 0, alt = (mods & 8u) != 0, shift = (mods & 3u) != 0;
    if (ctrl && scan == 0x14) { tab_new(home_url); return; }                     /* T */
    if (ctrl && scan == 0x11) { tab_close(cur); return; }                        /* W */
    if (ctrl && scan == 0x0f) { tab_next(); return; }                            /* Tab */
    if ((ctrl && scan == 0x26) || scan == 0x40) { addr_focus = 1; addr_fresh = 1; web_strcpy(addr, T()->url, sizeof addr); dirty = 1; return; }
    if ((ctrl && scan == 0x13) || scan == 0x3f) { reload(); return; }            /* R, F5 */
    if (scan == 0x62) { navigate(cur, "about:start", 0); return; }               /* Help */
    if (ctrl && scan == 0x17) { toggle_images(); return; }                      /* I */
    if (addr_focus) {
        unsigned l = web_strlen(addr);
        if (scan == 0x01) { addr_focus = 0; dirty = 1; return; }
        if (scan == 0x1c || scan == 0x72 || ch == 13u) { go_addr(); dirty = 1; return; }
        if (scan == 0x0e || ch == 8u) { if (addr_fresh) addr[0] = 0; else if (l) addr[l - 1u] = 0; addr_fresh = 0; dirty = 1; return; }
        if (ch >= 32u && ch < 127u && !ctrl) {
            if (addr_fresh) { addr[0] = 0; l = 0; addr_fresh = 0; }
            if (l + 1u < sizeof addr) { addr[l] = (char)ch; addr[l + 1u] = 0; }
            dirty = 1;
        }
        return;
    }
    if (scan == 0x01) { if (ld.state != L_IDLE) { ld_close(); say("Zatrzymano", 0); } return; }
    if ((alt && scan == 0x4b) || scan == 0x0e) { back(); return; }
    if (alt && scan == 0x4d) { forward(); return; }
    if (scan == 0x48) { scroll_by(shift ? -(page_h() - 30) : -45); return; }
    if (scan == 0x50) { scroll_by(shift ? page_h() - 30 : 45); return; }
    if (scan == 0x39) { scroll_by(shift ? -(page_h() - 30) : page_h() - 30); return; }
    if (scan == 0x47) { scroll_by(shift ? 0x3fffffff : -0x3fffffff); return; }   /* Clr/Home */
    if (ch >= 32u && ch < 127u && !ctrl && !alt) {          /* typing starts a new address */
        addr_focus = 1; addr_fresh = 0; addr[0] = (char)ch; addr[1] = 0; dirty = 1;
    }
}
static void toggle_images(void)
{
    tab_t *t = T();
    images_on = !images_on;
    say(images_on ? "Obrazki w\xc5\x82\xc4\x85" "czone" : "Obrazki wy\xc5\x82\xc4\x85" "czone (klik na ramk\xc4\x99 lub [opis] - jeden obrazek)", 0);
    if (t->page.imgtab) relayout(t, 1);
}
static void mouse(int x, int y, unsigned buttons)
{
    tab_t *t = T();
    unsigned left = buttons & 1u, right = buttons & 2u;
    unsigned press_l = left && !(prev_buttons & 1u), press_r = right && !(prev_buttons & 2u);
    int ph = page_h();
    prev_buttons = buttons;
    if (drag_sb) {
        if (!left) { drag_sb = 0; dirty = 1; return; }
        if (t->page.height > ph) {
            int th = (int)((int32_t)ph * ph / t->page.height); if (th < 16) th = 16;
            t->scroll = drag_s0 + (int32_t)(y - drag_y0) * (t->page.height - ph) / (ph - th);
            clamp_scroll(t); dirty = 1;
        }
        return;
    }
    if (!press_l && !press_r) {
        /* hover */
        int link = 0;
        if (y >= PAGE_Y && y < PAGE_Y + ph && x < page_w()) {
            int32_t i = web_item_at(&t->page, x, y - PAGE_Y + t->scroll);
            if (i >= 0) link = t->page.items[i].link;
        }
        if (link != hover_link) { hover_link = link; dirty = 1; }
        return;
    }
    if (y < TAB_H) {
        struct tabpos pos[TABS_MAX]; unsigned i; int endx = 2;
        tab_geometry(pos);
        for (i = 0; i < ntabs_max; ++i) if (tabs[i].used) {
            endx = pos[i].x + pos[i].w + 2;
            if (x >= pos[i].x && x < pos[i].x + pos[i].w) {
                if (press_r || x >= pos[i].x + pos[i].w - 16) tab_close(i); else tab_select(i);
                return;
            }
        }
        if (x >= endx && x < endx + 26) tab_new(home_url);
        return;
    }
    if (y < PAGE_Y) {
        if (x < 30) back(); else if (x < 58) forward();
        else if (x < 86) { if (ld.state != L_IDLE && ld.tab == (int)cur) { ld_close(); say("Zatrzymano", 0); } else reload(); }
        else if (x < 114) navigate(cur, home_url, 0);
        else if (x >= 116 && x < 150) toggle_images();
        else if (x >= 156) { addr_focus = 1; addr_fresh = 1; web_strcpy(addr, t->url, sizeof addr); }
        dirty = 1;
        return;
    }
    if (y >= PAGE_Y + ph) return;
    if (x >= W - SB_W) {
        if (t->page.height > ph) {
            int th = (int)((int32_t)ph * ph / t->page.height), ty; if (th < 16) th = 16;
            ty = PAGE_Y + (int)(t->scroll * (ph - th) / (t->page.height - ph));
            if (y < ty) scroll_by(-(ph - 30)); else if (y >= ty + th) scroll_by(ph - 30);
            else { drag_sb = 1; drag_y0 = y; drag_s0 = t->scroll; dirty = 1; }
        }
        return;
    }
    if (addr_focus) { addr_focus = 0; dirty = 1; }
    {   int32_t i = web_item_at(&t->page, x, y - PAGE_Y + t->scroll);
        if (i >= 0) {
            const witem_t *it = &t->page.items[i];
            unsigned im = it->pad ? it->pad - 1u : 0xffffu;
            /* an image that is not loaded: right click (or a click when it is no link) loads it */
            if (im < t->page.nimgtab && t->imgtab[im].state == WIS_IDLE && (press_r || !it->link)) {
                t->imgtab[im].state = WIS_QUEUED; dirty = 1; say("Pobieram obrazek...", 0); return; }
            if (it->link) open_link(it->link, press_r != 0);
        }
    }
}
static void event(const gui_message_t *m)
{
    if (m->sender) return;
    ent_add(m->v[1] ^ m->v[2] << 7);
    if (m->v[0] == WCLS) { quit = 1; return; }
    if (m->v[0] == WMOV) { wx = (int16_t)(m->v[1] >> 16); wy = (int16_t)m->v[1]; dirty = 1; return; }
    if (m->v[0] == KKEY && ((m->v[1] >> 24) & 255u) == 1u) { key(m->v[1] & 127u, m->v[2] & 255u, (m->v[1] >> 16) & 255u); return; }
    if (m->v[0] == KMOU) {
        int x = (int16_t)(m->v[1] >> 16) - wx, y = (int16_t)m->v[1] - wy - 16;
        unsigned b = (m->v[2] >> 24) & 7u;
        if (x < 0 || x >= W || y < 0 || y >= H) { if (!drag_sb) { prev_buttons = b; if (hover_link) { hover_link = 0; dirty = 1; } return; } }
        mouse(x, y, b);
    }
}

/* --- start ---------------------------------------------------------------------------------------- */
static void *alloc(uint32_t bytes, int tt) { int32_t r = gui_call(ATOS_CALL_ALLOC, bytes, tt ? 1u : 0u, 0, 0); return r > 0 ? (void *)(uintptr_t)(uint32_t)r : 0; }
int app_main(void)
{
    gui_message_t m; int32_t g; unsigned budget; uint32_t arena_bytes = 0;
    static const uint32_t sizes[] = {12u << 20, 8u << 20, 4u << 20, 2u << 20};
    unsigned i;
    gfx_pid = lookup("SYSTEM.GFX"); if (gfx_pid < 0) return 1;
    my_pid = (uint32_t)gui_call(ATOS_CALL_GETPID, 0, 0, 0, 0);
    g = gfx(30, 0, 0, 0);
    if (g > 0) {
        int sw = (int)((uint32_t)g >> 16), sh = (int)(uint16_t)g;
        W = sw - 40 > 900 ? 900 : sw - 40; H = sh - 70 > 640 ? 640 : sh - 70;
        if (W < 400) W = sw;
        if (H < 240) H = sh - 20;
        W &= ~3;
        wx = (sw - W) / 2; wy = (sh - H - 16) / 2; if (wy < 20) wy = 20;
    }
    fb = (uint8_t *)alloc((uint32_t)W * (uint32_t)H, 1);
    if (!fb) return 2;
    for (i = 0; i < sizeof sizes / sizeof sizes[0] && !arena; ++i) { arena = (uint8_t *)alloc(sizes[i], 1); if (arena) arena_bytes = sizes[i]; }
    if (!arena) { arena = (uint8_t *)alloc(768u << 10, 0); arena_bytes = 768u << 10; }
    if (!arena) return 3;
    {   uint32_t cb = arena_bytes >= (4u << 20) ? (1u << 20) : (192u << 10);
        web_css_memory(arena, cb); arena += cb; arena_bytes -= cb; }
    /* one image download + the decoder's tables and rows */
    img_buf_cap = arena_bytes >= (8u << 20) ? (1u << 20) : arena_bytes >= (4u << 20) ? (512u << 10) : 0;
    img_scratch_cap = img_buf_cap ? (384u << 10) : 0;
    img_buf = arena; arena += img_buf_cap; img_scratch = arena; arena += img_scratch_cap; arena_bytes -= img_buf_cap + img_scratch_cap;
    ntabs_max = arena_bytes / (1792u << 10); if (ntabs_max > TABS_MAX) ntabs_max = TABS_MAX; if (!ntabs_max) ntabs_max = 1;
    slot_bytes = (arena_bytes / ntabs_max) & ~15u;
    surf.pix = fb; surf.w = W; surf.h = H; surf.pitch = W; surf.cx0 = 0; surf.cy0 = 0; surf.cx1 = W; surf.cy1 = H;
    if (gfx(20, ((uint32_t)(uint16_t)wx << 16) | (uint16_t)wy, ((uint32_t)W << 16) | (uint32_t)(H + 16), 0) < 0) return 4;
    (void)gfx(21, (uint32_t)(uintptr_t)"WebATOS", 0, 0);
    /* colours: use the palette as it is (desktop theme + icon colours), each
       of our colours drawn with the nearest entry; 236..251 belong to TOS
       windows and demos.  An older kernel cannot read the palette: then set
       our 20 entries as before. */
    {   static uint16_t pal[256]; unsigned k, any = 0;
        if (gui_call(ATOS_CALL_PALETTE, 0x80000000u, 256, pal, 0) == 0) for (k = 2; k < 236u; ++k) any |= pal[k];
        if (any) {
            for (i = 0; i < 22u; ++i) {
                uint16_t want = i == 0u ? 0x000u : i == 1u ? 0xfffu : web_palette[i - 2u];
                int wr = want >> 8 & 15, wg = want >> 4 & 15, wb = want & 15; uint32_t best = 0xffffffffu; unsigned bi = 0;
                for (k = 0; k < 236u; ++k) {
                    int r = pal[k] >> 8 & 15, g2 = pal[k] >> 4 & 15, b = pal[k] & 15;
                    uint32_t d = (uint32_t)((r - wr) * (r - wr) * 3 + (g2 - wg) * (g2 - wg) * 4 + (b - wb) * (b - wb) * 2);
                    if (d < best) { best = d; bi = k; }
                }
                web_map_set((uint8_t)(i == 0u ? WC_BLACK : i == 1u ? WC_WHITE : WC_BASE + i - 2u), (uint8_t)bi);
            }
            pal_borrowed = 0;
            wimg_palette(pal, 236);              /* images: dithered to the same palette */
            real_white = web_map_get(WC_WHITE);
        } else {
            img_buf_cap = 0;                     /* no palette to dither to: no images */
            for (i = 0; i < 20u; ++i) pal[i] = web_palette[i];
            (void)gui_call(ATOS_CALL_PALETTE, WC_BASE, 20, pal, 0);
            pal_borrowed = 1;
        }
    }
    load_config();
    /* HTTPS: root certificates and the clock */
    {   static rtc_datetime_t dt; uint32_t sz[2] = {0, 0};
        if (gui_call(ATOS_CALL_DATETIME, 0, 0, &dt, 0) == 1 && dt.year >= 2024 && dt.month >= 1 && dt.month <= 12) {
            wtls_time(wtls_days(dt.year, dt.month, dt.day), (uint32_t)dt.hour * 3600u + dt.minute * 60u + dt.second);
            time_known = 1; }
        if (gui_call(ATOS_CALL_STAT, 0, 0, (void *)"\\SYSTEM\\WEB\\CACERTS.BIN", sz) >= 0 && sz[0] > 6u && sz[0] < (1u << 20)) {
            char *blob = (char *)alloc(sz[0] + 16u, 1); void *idx = alloc(32768u, 1);
            if (blob && idx && read_file("\\SYSTEM\\WEB\\CACERTS.BIN", blob, sz[0] + 16u) > 0 &&
                wtls_anchors((const uint8_t *)blob, sz[0], idx, 32768u) > 0) tls_ready = 1;
        }
        ent_add((uint32_t)(uintptr_t)fb); ent_add(sz[0]);
    }
    {   static system_report_t rep; int cpu = 3;
        if (gui_call(ATOS_CALL_SYSTEM_REPORT, sizeof rep, 0, &rep, 0) == 0 && rep.magic == SYSREPORT_MAGIC) cpu = (int)rep.cpu;
        wtls_set_cpu(cpu);
        wtls_clock(hires);
        images_on = images_cfg >= 0 ? images_cfg : cpu >= 4;      /* 040/060: on; 030: off, a click loads */
        small_images = cpu < 4;
        if (!img_buf_cap) images_on = 0;
        whttp_set_extra(small_images && proxy_host[0] ? "X-ATOS-Images: small\r\n" : 0);
    }
    if (start_urls[0]) {
        char *p = start_urls;
        while (*p) {
            char *e = p; while (*e && *e != '|') ++e;
            if (*e) *e++ = 0;
            if (*p) (void)tab_new_ex(p, 1);
            p = e;
        }
        tab_select(0);
    }
    if (!tab_count()) tab_new(home_url);
    draw_all();
    if (gui_call(89, (uint32_t)W, (uint32_t)H, fb, 0) < 0) {
        /* BLIT8 needs an 8 bpp screen (graphics card mode) */
        (void)gfx(20, 0, 0, 0); return 5;
    }
    (void)gfx(32, 0, 0, my_pid);
    while (!quit) {
        budget = 0;
        while (budget++ < 24 && (pop(&m) || receive(&m, 0) == 0)) { event(&m); if (quit) break; }
        if (quit) break;
        if (ld.state != L_IDLE) ld_poll();
        else {
            int started = 0;
            for (i = 0; i < ntabs_max && !started; ++i) if (tabs[i].used && tabs[i].pending) {
                tabs[i].pending = 0; navigate(i, tabs[i].url, 0); started = 1; }
            /* stylesheets first (they are fetched before), then images: this tab, then the others */
            if (!started && tabs[cur].used && tabs[cur].css_next == 0xff) started = img_next(cur);
            for (i = 0; i < ntabs_max && !started; ++i) if (tabs[i].used && i != cur && tabs[i].css_next == 0xff) started = img_next(i);
            if (!started && tabs[cur].used) {
                tab_t *t = &tabs[cur]; unsigned k, waiting = 0;
                for (k = 0; k < t->page.nimgtab; ++k) if (t->imgtab[k].state == WIS_QUEUED || t->imgtab[k].state == WIS_LOADING) ++waiting;
                if (!waiting && t->page.nimgtab && status[0] == 'O' && status[1] == 'b') say("Gotowe", 0);
            }
        }
        /* a finished image changes the layout: not after every image (slow on the 030) */
        for (i = 0; i < ntabs_max; ++i) if (tabs[i].used && tabs[i].img_relayout) {
            tab_t *t = &tabs[i]; unsigned k, waiting = 0;
            for (k = 0; k < t->page.nimgtab; ++k) if (t->imgtab[k].state == WIS_QUEUED || t->imgtab[k].state == WIS_LOADING) ++waiting;
            if (!waiting || hires() - t->img_relayout_at > 3u * HZ) { relayout(t, 1); t->img_relayout_at = hires(); }
        }
        if (dirty) draw_all();
        if (ld.state == L_IDLE || ld.state == L_CONNECT || ld.state == L_DNS) pause_tick();
    }
    if (ld.state != L_IDLE) ld_close();
    if (pal_borrowed) (void)gui_call(ATOS_CALL_PALETTE, 0, 0, 0, 0);
    (void)gfx(20, 0, 0, 0);
    return 0;
}
