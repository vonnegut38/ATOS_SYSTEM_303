/* NET.SYS - TCP/IP over the NetUSBee Ethernet half (RTL8019AS, NE2000), polled.
 *
 * Bus (EtherNEC wiring, A15 = 0; the USB half uses A15 = 1):
 *   register read : word read at 0xFFFA0000 + (reg << 9), byte on D8-D15
 *   register write: byte read at 0xFFFB0000 + (reg << 9) + (value << 1)
 * 8-bit mode: PROM (MAC, every byte twice) at 0x0000, 16 KB RAM at 0x4000:
 * transmit buffer 0x40-0x45, receive ring 0x46-0x7F.
 *
 * Stack: Ethernet II, ARP (8-entry cache), IPv4 (no fragments), ICMP echo,
 * UDP, DHCP client, DNS (A records), TCP client connections (4, MSS 1460,
 * 8 KB send / 16 KB receive buffers, go-back-N retransmission).
 * Built for 68020+ (32-bit MUL/DIV in hardware); position independent, no
 * initialised pointer tables. */
#include "kernel_module.h"
#include "kernel_timer.h"
#include "kernel_net_service.h"

int net_module_main(const kernel_module_api_t *api);

#define NE_RD(r)    (*(volatile uint16_t *)(0xfffa0000UL + ((uint32_t)(r) << 9)))
#define NE_WR(r, v) (*(volatile uint8_t *)(0xfffb0000UL + ((uint32_t)(r) << 9) + ((uint32_t)((v) & 0xffu) << 1)))
#define CR 0x00
#define P0_PSTART 0x01
#define P0_PSTOP  0x02
#define P0_BNRY   0x03
#define P0_TPSR   0x04
#define P0_TBCR0  0x05
#define P0_TBCR1  0x06
#define P0_ISR    0x07
#define P0_RSAR0  0x08
#define P0_RSAR1  0x09
#define P0_RBCR0  0x0a
#define P0_RBCR1  0x0b
#define P0_RCR    0x0c
#define P0_TCR    0x0d
#define P0_DCR    0x0e
#define P0_IMR    0x0f
#define P1_CURR   0x07
#define NE_DATA   0x10
#define NE_RESET  0x1f
#define TX_PAGE   0x40
#define RX_START  0x46
#define RX_STOP   0x80

static volatile uint8_t sink8;
static const kernel_timer_service_t *timer;
static uint32_t hz = 50u;
static uint32_t stats[5];
static kernel_net_service_t svc;
static uint8_t mac[6], present;
static uint32_t my_ip, my_mask, my_gw, my_dns;
static const kernel_module_api_t *kapi;
static uint8_t cfg_dhcp = 1;
static uint32_t cfg_ip, cfg_mask, cfg_gw, cfg_dns;
static char cfg_host[16] = {'A', 'T', 'A', 'R', 'I', 0};
static uint8_t txf[1536], rxf[1536], arpf[64];
static uint16_t ip_id = 1;

static unsigned rd(unsigned r) { return (NE_RD(r) >> 8) & 0xffu; }
static void wr(unsigned r, unsigned v) { sink8 = NE_WR(r, v); }
static uint32_t now(void) { return timer ? timer->ticks() : 0u; }

static void mcopy(void *d, const void *s, uint32_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; }
static void mzero(void *d, uint32_t n) { uint8_t *a = d; while (n--) *a++ = 0; }
static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t g32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void p16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void p32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

/* --- RTL8019 ------------------------------------------------------------------ */
static void ne_dma_read(unsigned addr, uint8_t *d, unsigned n)
{
    wr(P0_RBCR0, n); wr(P0_RBCR1, n >> 8);
    wr(P0_RSAR0, addr); wr(P0_RSAR1, addr >> 8);
    wr(CR, 0x0a);                                    /* remote read, start */
    while (n--) *d++ = (uint8_t)rd(NE_DATA);
    wr(P0_ISR, 0x40);
}
static void ne_dma_write(unsigned addr, const uint8_t *s, unsigned n)
{
    unsigned t;
    wr(P0_ISR, 0x40);
    wr(P0_RBCR0, n); wr(P0_RBCR1, n >> 8);
    wr(P0_RSAR0, addr); wr(P0_RSAR1, addr >> 8);
    wr(CR, 0x12);                                    /* remote write, start */
    while (n--) wr(NE_DATA, *s++);
    for (t = 0; t < 20000u && !(rd(P0_ISR) & 0x40u); ++t) {}
    wr(P0_ISR, 0x40);
}
static int ne_init(void)
{
    uint8_t prom[32];
    unsigned i, t;
    {   uint8_t v = (uint8_t)rd(NE_RESET);           /* read + write of the reset port resets */
        for (t = 0; t < 2000u; ++t) {}
        wr(NE_RESET, v); }
    for (t = 0; t < 20000u && !(rd(P0_ISR) & 0x80u); ++t) {}
    if (!(rd(P0_ISR) & 0x80u)) return 0;
    wr(CR, 0x21);                                    /* page 0, stop, abort DMA */
    if (rd(0x0a) != 'P' || rd(0x0b) != 'p') return 0;   /* RTL8019 ID */
    wr(P0_DCR, 0x48);                                /* byte transfers, normal, FIFO 8 */
    wr(P0_RBCR0, 0); wr(P0_RBCR1, 0);
    wr(P0_RCR, 0x20);                                /* monitor while setting up */
    wr(P0_TCR, 0x02);                                /* internal loopback */
    wr(P0_ISR, 0xff); wr(P0_IMR, 0x00);
    ne_dma_read(0, prom, 32);
    /* 8-bit mode returns every PROM byte twice on most boards */
    if (prom[0] == prom[1] && prom[2] == prom[3] && prom[4] == prom[5])
        for (i = 0; i < 6u; ++i) mac[i] = prom[i * 2u];
    else
        for (i = 0; i < 6u; ++i) mac[i] = prom[i];
    wr(P0_TPSR, TX_PAGE); wr(P0_PSTART, RX_START); wr(P0_PSTOP, RX_STOP);
    wr(P0_BNRY, RX_START);
    wr(CR, 0x61);                                    /* page 1 */
    for (i = 0; i < 6u; ++i) wr(1 + i, mac[i]);
    for (i = 0; i < 8u; ++i) wr(8 + i, 0x00);
    wr(P1_CURR, RX_START + 1);
    wr(CR, 0x22);                                    /* page 0, start */
    wr(P0_ISR, 0xff);
    wr(P0_TCR, 0x00);                                /* normal transmit */
    wr(P0_RCR, 0x04);                                /* our address + broadcast */
    return 1;
}
static int ne_send(unsigned len)
{
    unsigned t;
    if (len < 60u) { mzero(txf + len, 60u - len); len = 60u; }
    for (t = 0; t < 30000u && (rd(CR) & 0x04u); ++t) {}   /* previous frame still going */
    ne_dma_write(TX_PAGE << 8, txf, len);
    wr(P0_TPSR, TX_PAGE); wr(P0_TBCR0, len); wr(P0_TBCR1, len >> 8);
    wr(CR, 0x26);                                    /* transmit, start, no DMA */
    ++stats[0];
    return 1;
}
static void ne_send_buf(const uint8_t *f, unsigned len)
{
    unsigned t;
    for (t = 0; t < 30000u && (rd(CR) & 0x04u); ++t) {}
    ne_dma_write(TX_PAGE << 8, f, len);
    wr(P0_TPSR, TX_PAGE); wr(P0_TBCR0, len); wr(P0_TBCR1, len >> 8);
    wr(CR, 0x26);
    ++stats[0];
}

/* --- Ethernet / ARP --------------------------------------------------------- */
static const uint8_t bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
typedef struct { uint32_t ip; uint8_t mac[6]; uint32_t when; } arp_t;
static arp_t arp[8];
static uint32_t arp_asked_ip, arp_asked_at;

static void arp_learn(uint32_t ip, const uint8_t *m)
{
    unsigned i, old = 0;
    if (!ip) return;
    for (i = 0; i < 8u; ++i) if (arp[i].ip == ip) { mcopy(arp[i].mac, m, 6); arp[i].when = now(); return; }
    for (i = 1; i < 8u; ++i) if (arp[i].when < arp[old].when) old = i;
    arp[old].ip = ip; mcopy(arp[old].mac, m, 6); arp[old].when = now();
}
static const uint8_t *arp_find(uint32_t ip)
{
    unsigned i;
    for (i = 0; i < 8u; ++i) if (arp[i].ip == ip && ip) return arp[i].mac;
    return 0;
}
static void arp_send(unsigned op, const uint8_t *tmac, uint32_t tip)
{
    uint8_t *a = arpf + 14;
    mcopy(arpf, op == 1 ? bcast : tmac, 6); mcopy(arpf + 6, mac, 6); p16(arpf + 12, 0x0806);
    p16(a, 1); p16(a + 2, 0x0800); a[4] = 6; a[5] = 4; p16(a + 6, op);
    mcopy(a + 8, mac, 6); p32(a + 14, my_ip);
    if (op == 1) mzero(a + 18, 6); else mcopy(a + 18, tmac, 6);
    p32(a + 24, tip);
    mzero(arpf + 42, 18);
    ne_send_buf(arpf, 60);
}
static void arp_input(const uint8_t *a, unsigned n)
{
    uint32_t sip, tip;
    if (n < 28u || g16(a) != 1 || g16(a + 2) != 0x0800) return;
    sip = g32(a + 14); tip = g32(a + 24);
    if (my_ip && tip == my_ip) {
        arp_learn(sip, a + 8);
        if (g16(a + 6) == 1) arp_send(2, a + 8, sip);
    } else if (g16(a + 6) == 2)
        arp_learn(sip, a + 8);
}

/* --- IPv4 ------------------------------------------------------------------- */
static uint32_t csum_add(uint32_t s, const uint8_t *p, unsigned n)
{
    while (n > 1u) { s += (uint32_t)(p[0] << 8 | p[1]); p += 2; n -= 2; }
    if (n) s += (uint32_t)p[0] << 8;
    return s;
}
static uint16_t csum_fold(uint32_t s)
{
    while (s >> 16) s = (s & 0xffffu) + (s >> 16);
    return (uint16_t)~s;
}
#define IPH (txf + 14)
#define IPDATA (txf + 34)
/* Payload already at IPDATA.  0 = sent, -1 = no route (ARP asked, retry later). */
static int ip_send(unsigned proto, uint32_t dst, unsigned len)
{
    const uint8_t *m;
    uint32_t hop = dst;
    if (dst == 0xffffffffu) m = bcast;
    else {
        if (my_mask && (dst & my_mask) != (my_ip & my_mask) && my_gw) hop = my_gw;
        m = arp_find(hop);
        if (!m) {
            if (arp_asked_ip != hop || now() - arp_asked_at >= hz / 4u) {
                arp_asked_ip = hop; arp_asked_at = now();
                arp_send(1, 0, hop);
            }
            return -1;
        }
    }
    mcopy(txf, m, 6); mcopy(txf + 6, mac, 6); p16(txf + 12, 0x0800);
    IPH[0] = 0x45; IPH[1] = 0; p16(IPH + 2, 20u + len); p16(IPH + 4, ip_id++); p16(IPH + 6, 0x4000);
    IPH[8] = 64; IPH[9] = (uint8_t)proto; p16(IPH + 10, 0);
    p32(IPH + 12, my_ip); p32(IPH + 16, dst);
    p16(IPH + 10, csum_fold(csum_add(0, IPH, 20)));
    return ne_send(34u + len) ? 0 : -1;
}

/* --- ICMP echo -------------------------------------------------------------- */
static uint16_t ping_seq;
static uint32_t ping_ip, ping_sent, ping_rtt;
static uint8_t ping_state;            /* 0 idle, 1 waiting, 2 got reply */
static void icmp_input(uint32_t src, const uint8_t *p, unsigned n)
{
    if (n < 8u) return;
    if (p[0] == 8) {                                 /* echo request: answer */
        if (n > 1400u) return;
        mcopy(IPDATA, p, n);
        IPDATA[0] = 0; p16(IPDATA + 2, 0);
        p16(IPDATA + 2, csum_fold(csum_add(0, IPDATA, n)));
        (void)ip_send(1, src, n);
    } else if (p[0] == 0 && ping_state == 1 && src == ping_ip && g16(p + 6) == ping_seq) {
        ping_rtt = now() - ping_sent; ping_state = 2;
    }
}
static int net_ping(uint32_t ip, uint32_t *rtt)
{
    if (ping_state == 2 && ip == ping_ip) { ping_state = 0; if (rtt) *rtt = ping_rtt; return 1; }
    if (ping_state == 1 && ip == ping_ip && now() - ping_sent < hz) return 0;
    if (!my_ip) return 0;
    ping_ip = ip; ++ping_seq;
    IPDATA[0] = 8; IPDATA[1] = 0; p16(IPDATA + 2, 0); p16(IPDATA + 4, 0x4154); p16(IPDATA + 6, ping_seq);
    mcopy(IPDATA + 8, "ATOS ping 0123456789abcdef", 26);
    p16(IPDATA + 2, csum_fold(csum_add(0, IPDATA, 34)));
    ping_sent = now();
    ping_state = ip_send(1, ip, 34) == 0 ? 1 : 0;
    if (!ping_state) { ping_state = 1; ping_sent = now() - hz + hz / 4u; }   /* ARP pending: retry soon */
    return 0;
}

/* --- UDP -------------------------------------------------------------------- */
#define UDPDATA (txf + 42)
static int udp_send(unsigned sport, uint32_t dst, unsigned dport, unsigned len)
{
    p16(IPDATA, sport); p16(IPDATA + 2, dport); p16(IPDATA + 4, 8u + len); p16(IPDATA + 6, 0);
    return ip_send(17, dst, 8u + len);
}

/* --- DHCP client ------------------------------------------------------------- */
static uint8_t dhcp_state;            /* 0 off, 1 discover, 2 request, 3 bound */
static uint32_t dhcp_xid, dhcp_offer, dhcp_server, dhcp_sent, dhcp_lease_end;
static void dhcp_send(unsigned type)
{
    uint8_t *d = UDPDATA, *o;
    uint32_t saved = my_ip;
    mzero(d, 300);
    d[0] = 1; d[1] = 1; d[2] = 6; p32(d + 4, dhcp_xid); p16(d + 10, 0x8000);
    mcopy(d + 28, mac, 6);
    p32(d + 236, 0x63825363u);
    o = d + 240;
    *o++ = 53; *o++ = 1; *o++ = (uint8_t)type;
    *o++ = 61; *o++ = 7; *o++ = 1; mcopy(o, mac, 6); o += 6;
    {   unsigned hl = 0; while (cfg_host[hl] && hl < 15u) ++hl;
        if (hl) { *o++ = 12; *o++ = (uint8_t)hl; mcopy(o, cfg_host, hl); o += hl; } }
    if (type == 3) {
        *o++ = 50; *o++ = 4; p32(o, dhcp_offer); o += 4;
        *o++ = 54; *o++ = 4; p32(o, dhcp_server); o += 4;
    }
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 15;
    *o++ = 255;
    my_ip = 0;
    (void)udp_send(68, 0xffffffffu, 67, 300);
    my_ip = saved;
    dhcp_sent = now();
}
static void dhcp_input(const uint8_t *d, unsigned n)
{
    const uint8_t *o, *end = d + n;
    unsigned type = 0;
    uint32_t mask = 0, gw = 0, dns = 0, server = 0, lease = 0;
    if (n < 244u || d[0] != 2 || g32(d + 4) != dhcp_xid || g32(d + 236) != 0x63825363u) return;
    for (o = d + 240; o + 1 < end && *o != 255; ) {
        unsigned code = *o++, len;
        if (!code) continue;
        len = *o++;
        if (o + len > end) break;
        if (code == 53 && len) type = o[0];
        else if (code == 1 && len >= 4) mask = g32(o);
        else if (code == 3 && len >= 4) gw = g32(o);
        else if (code == 6 && len >= 4) dns = g32(o);
        else if (code == 54 && len >= 4) server = g32(o);
        else if (code == 51 && len >= 4) lease = g32(o);
        o += len;
    }
    if (type == 2 && dhcp_state == 1) {               /* OFFER */
        dhcp_offer = g32(d + 16); dhcp_server = server; dhcp_state = 2; dhcp_send(3);
    } else if (type == 5 && dhcp_state == 2) {        /* ACK */
        my_ip = g32(d + 16); my_mask = mask ? mask : 0xffffff00u; my_gw = gw; my_dns = cfg_dns ? cfg_dns : dns;
        dhcp_state = 3;
        if (lease > 86400u) lease = 86400u;
        dhcp_lease_end = now() + (lease ? lease : 3600u) * hz;
    } else if (type == 6 && dhcp_state == 2) {        /* NAK */
        dhcp_state = 1; dhcp_send(1);
    }
}
static void dhcp_tick(void)
{
    if (!cfg_dhcp) return;                            /* static address */
    if (dhcp_state == 3) {
        if ((int32_t)(now() - dhcp_lease_end) > 0) { dhcp_state = 1; dhcp_xid += 0x10001u; dhcp_send(1); }
        return;
    }
    if (now() - dhcp_sent >= 2u * hz) {
        if (dhcp_state == 2) dhcp_send(3);
        else { dhcp_state = 1; dhcp_send(1); }
    }
}

/* --- DNS resolver (one query at a time, A records) -------------------------- */
static char dns_name[64];
static uint8_t dns_state;            /* 0 idle, 1 waiting, 2 done, 3 failed */
static uint16_t dns_id;
static uint32_t dns_ip, dns_sent, dns_tries;
static int name_equal(const char *a, const char *b)
{
    while (*a && *b) { char x = *a++, y = *b++; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return 0; }
    return *a == *b;
}
static int parse_ip(const char *s, uint32_t *ip)
{
    uint32_t v = 0, part = 0; unsigned dots = 0, digits = 0;
    for (;; ++s) {
        if (*s >= '0' && *s <= '9') { part = part * 10u + (uint32_t)(*s - '0'); if (part > 255u || ++digits > 3u) return 0; }
        else if (*s == '.' || !*s) {
            if (!digits) return 0;
            v = v << 8 | part; part = 0; digits = 0;
            if (!*s) break;
            if (++dots > 3u) return 0;
        } else return 0;
    }
    if (dots != 3u) return 0;
    *ip = v; return 1;
}
static void dns_send(void)
{
    uint8_t *q = UDPDATA;
    const char *s = dns_name;
    unsigned n;
    p16(q, dns_id); p16(q + 2, 0x0100); p16(q + 4, 1); p16(q + 6, 0); p16(q + 8, 0); p16(q + 10, 0);
    q += 12;
    while (*s) {
        uint8_t *len = q++; n = 0;
        while (*s && *s != '.') { *q++ = (uint8_t)*s++; ++n; }
        *len = (uint8_t)n;
        if (*s == '.') ++s;
    }
    *q++ = 0; p16(q, 1); p16(q + 2, 1); q += 4;
    dns_sent = now();
    (void)udp_send(1053, my_dns, 53, (unsigned)(q - UDPDATA));
}
static void dns_input(const uint8_t *d, unsigned n)
{
    const uint8_t *p = d + 12, *end = d + n;
    unsigned qd, an;
    if (dns_state != 1 || n < 12u || g16(d) != dns_id || !(d[2] & 0x80)) return;
    if ((d[3] & 0x0f) != 0) { dns_state = 3; return; }
    qd = g16(d + 4); an = g16(d + 6);
    while (qd--) { while (p < end && *p) { if ((*p & 0xc0) == 0xc0) { ++p; break; } p += *p + 1; } p += 5; }
    while (an-- && p < end) {
        unsigned type, len;
        if ((*p & 0xc0) == 0xc0) p += 2; else { while (p < end && *p) p += *p + 1; ++p; }
        if (p + 10 > end) break;
        type = g16(p); len = g16(p + 8); p += 10;
        if (type == 1 && len == 4 && p + 4 <= end) { dns_ip = g32(p); dns_state = 2; return; }
        p += len;
    }
    dns_state = 3;
}
static int net_dns_lookup(const char *name, uint32_t *ip)
{
    unsigned i;
    if (!name || !ip) return -1;
    if (parse_ip(name, ip)) return 1;
    if (dns_state && name_equal(name, dns_name)) {
        if (dns_state == 2) { *ip = dns_ip; return 1; }
        if (dns_state == 3) { dns_state = 0; return -1; }
        if (now() - dns_sent >= 2u * hz) { if (++dns_tries > 3u) { dns_state = 0; return -1; } dns_send(); }
        return 0;
    }
    if (!my_dns) return my_ip ? -1 : 0;
    for (i = 0; i < 63u && name[i]; ++i) dns_name[i] = name[i];
    dns_name[i] = 0;
    ++dns_id; dns_tries = 0; dns_state = 1;
    dns_send();
    return 0;
}

/* --- TCP (client connections) ---------------------------------------------- */
#define TCP_SLOTS 6u
#define SBUF 8192u
#define RBUF 16384u
#define T_FREE 0u
#define T_SYN 1u
#define T_OPEN 2u
#define T_PEERFIN 3u
#define T_DONE 4u
#define T_ERR 5u
#define T_SYNRCV 6u                    /* passive open: SYN-ACK sent */
typedef struct {
    uint8_t state, close_req, fin_sent, fin_acked, peer_fin, passive, accepted;
    uint16_t lport, rport, mss, peer_wnd;
    uint32_t rip, iss, snd_una, snd_nxt, rcv_nxt;
    uint32_t s_len;                     /* bytes in sbuf, sbuf[0] = seq snd_una */
    uint32_t r_head, r_len;             /* ring */
    uint32_t rto, rto_at, tries, born, last_wnd;
    uint8_t *sbuf;                      /* SBUF bytes, kernel memory (TT) */
    uint8_t *rbuf;                      /* RBUF bytes */
} tcb_t;
static tcb_t tcbs[TCP_SLOTS];
#define LISTENERS 2u
static uint16_t listen_port[LISTENERS];
static uint16_t next_port = 49200;

static void tcp_raw(uint32_t rip, unsigned lport, unsigned rport, uint32_t seq, uint32_t ackno,
                    unsigned flags, uint32_t wnd, const uint8_t *data, unsigned len)
{
    uint8_t *h = IPDATA;
    unsigned hl = (flags & 0x02u) ? 24u : 20u;
    uint32_t s;
    if (wnd > 0xffffu) wnd = 0xffffu;
    p16(h, lport); p16(h + 2, rport); p32(h + 4, seq);
    p32(h + 8, (flags & 0x10u) ? ackno : 0u);
    h[12] = (uint8_t)(hl << 2); h[13] = (uint8_t)flags; p16(h + 14, wnd); p16(h + 16, 0); p16(h + 18, 0);
    if (hl == 24u) { h[20] = 2; h[21] = 4; p16(h + 22, 1460); }
    if (len) mcopy(h + hl, data, len);
    s = (my_ip >> 16) + (my_ip & 0xffffu) + (rip >> 16) + (rip & 0xffffu) + 6u + hl + len;   /* pseudo header */
    p16(h + 16, csum_fold(csum_add(s, h, hl + len)));
    (void)ip_send(6, rip, hl + len);
}
static void tcp_seg(tcb_t *t, uint32_t seq, unsigned flags, const uint8_t *data, unsigned len)
{
    uint32_t wnd = RBUF - t->r_len;
    t->last_wnd = wnd;
    tcp_raw(t->rip, t->lport, t->rport, seq, t->rcv_nxt, flags, wnd, data, len);
}
static void tcp_output(tcb_t *t)
{
    uint32_t inflight, wnd, room;
    if (t->state == T_SYN || t->state == T_SYNRCV) {
        if (t->snd_nxt == t->iss) {
            tcp_seg(t, t->iss, t->state == T_SYN ? 0x02 : 0x12, 0, 0);
            t->snd_nxt = t->iss + 1u; t->rto_at = now() + t->rto;
        }
        return;
    }
    if (t->state != T_OPEN && t->state != T_PEERFIN) return;
    wnd = t->peer_wnd ? t->peer_wnd : 1u;
    for (;;) {
        unsigned seg;
        inflight = t->snd_nxt - t->snd_una;
        if (inflight >= t->s_len) break;
        if (inflight >= wnd) break;
        room = wnd - inflight;
        seg = t->s_len - inflight;
        if (seg > t->mss) seg = t->mss;
        if (seg > room) seg = room;
        if (!seg) break;
        if (t->snd_nxt == t->snd_una) t->rto_at = now() + t->rto;
        tcp_seg(t, t->snd_nxt, 0x18, t->sbuf + inflight, seg);
        t->snd_nxt += seg;
    }
    if (t->close_req && !t->fin_sent && t->snd_nxt - t->snd_una == t->s_len) {
        tcp_seg(t, t->snd_una + t->s_len, 0x11, 0, 0);
        t->fin_sent = 1; t->rto_at = now() + t->rto;
    }
}
static void tcp_reset_to(uint32_t src, const uint8_t *h, unsigned dlen)
{
    unsigned fl = h[13];
    if (fl & 0x04u) return;
    if (fl & 0x10u) tcp_raw(src, g16(h + 2), g16(h), g32(h + 8), 0, 0x04, 0, 0, 0);
    else tcp_raw(src, g16(h + 2), g16(h), 0, g32(h + 4) + dlen + ((fl & 0x02u) ? 1u : 0u), 0x14, 0, 0, 0);
}
static void tcp_input(uint32_t src, const uint8_t *h, unsigned n)
{
    unsigned i, hl, fl, dlen;
    uint32_t seq, ack;
    tcb_t *t = 0;
    if (n < 20u) return;
    hl = (h[12] >> 4) * 4u;
    if (hl < 20u || hl > n) return;
    fl = h[13]; seq = g32(h + 4); ack = g32(h + 8); dlen = n - hl;
    for (i = 0; i < TCP_SLOTS; ++i)
        if (tcbs[i].state != T_FREE && tcbs[i].rip == src && tcbs[i].rport == g16(h) && tcbs[i].lport == g16(h + 2)) { t = &tcbs[i]; break; }
    if (!t && (fl & 0x17u) == 0x02u) {                        /* SYN to a listening port */
        unsigned l, port = g16(h + 2);
        for (l = 0; l < LISTENERS; ++l) if (listen_port[l] && listen_port[l] == port) break;
        if (l < LISTENERS) {
            for (i = 0; i < TCP_SLOTS && tcbs[i].state != T_FREE; ++i) {}
            if (i < TCP_SLOTS) {
                unsigned o;
                t = &tcbs[i];
                {   uint8_t *sb = t->sbuf, *rb = t->rbuf;
                    mzero(t, sizeof *t);
                    t->sbuf = sb; t->rbuf = rb; }
                t->rip = src; t->rport = g16(h); t->lport = (uint16_t)port; t->passive = 1;
                t->iss = now() * 2654435761u + ((uint32_t)i << 24) + seq;
                t->snd_una = t->snd_nxt = t->iss; t->rcv_nxt = seq + 1u; t->mss = 536; t->peer_wnd = g16(h + 14);
                for (o = 20; o + 1u < hl; ) {
                    unsigned k = h[o];
                    if (k == 0) break;
                    if (k == 1) { ++o; continue; }
                    if (k == 2 && h[o + 1] == 4 && o + 4u <= hl) { t->mss = g16(h + o + 2); if (t->mss > 1460u) t->mss = 1460u; if (t->mss < 256u) t->mss = 256u; }
                    o += h[o + 1] ? h[o + 1] : 1u;
                }
                t->rto = hz; t->born = now(); t->state = T_SYNRCV;
                tcp_output(t);                                  /* SYN-ACK */
                return;
            }
        }
    }
    if (!t) { tcp_reset_to(src, h, dlen); return; }
    if (fl & 0x04u) { if (t->state != T_DONE) t->state = T_ERR; return; }
    t->peer_wnd = g16(h + 14);
    if (t->state == T_SYNRCV) {
        if ((fl & 0x02u) && !(fl & 0x10u)) { t->snd_nxt = t->iss; tcp_output(t); return; }   /* SYN again */
        if (!(fl & 0x10u) || ack != t->iss + 1u) return;
        t->snd_una = t->snd_nxt = t->iss + 1u;
        t->state = T_OPEN; t->tries = 0; t->rto = hz;
    }
    if (t->state == T_SYN) {
        if ((fl & 0x12u) == 0x12u && ack == t->iss + 1u) {
            unsigned o;
            t->rcv_nxt = seq + 1u; t->snd_una = t->snd_nxt = t->iss + 1u;
            t->state = T_OPEN; t->tries = 0; t->rto = hz;
            for (o = 20; o + 1u < hl; ) {
                unsigned k = h[o];
                if (k == 0) break;
                if (k == 1) { ++o; continue; }
                if (k == 2 && h[o + 1] == 4 && o + 4u <= hl) { t->mss = g16(h + o + 2); if (t->mss > 1460u) t->mss = 1460u; if (t->mss < 256u) t->mss = 256u; }
                o += h[o + 1] ? h[o + 1] : 1u;
            }
            tcp_seg(t, t->snd_nxt, 0x10, 0, 0);
            tcp_output(t);
        }
        return;
    }
    if (fl & 0x10u) {                                       /* ACK */
        uint32_t acked = ack - t->snd_una;
        uint32_t limit = t->s_len + (t->fin_sent ? 1u : 0u);
        if (acked && acked <= limit) {
            uint32_t data = acked > t->s_len ? t->s_len : acked, k;
            for (k = 0; k + data < t->s_len; ++k) t->sbuf[k] = t->sbuf[k + data];
            t->s_len -= data;
            t->snd_una += data;
            if ((int32_t)(t->snd_nxt - t->snd_una) < 0) t->snd_nxt = t->snd_una;
            if (acked > data) t->fin_acked = 1;
            t->tries = 0; t->rto = hz;
            t->rto_at = now() + t->rto;
        }
    }
    if (dlen || (fl & 0x01u)) {
        if (seq == t->rcv_nxt) {
            uint32_t free = RBUF - t->r_len, take = dlen > free ? free : dlen, k, pos;
            pos = t->r_head + t->r_len;
            for (k = 0; k < take; ++k) { if (pos >= RBUF) pos -= RBUF; t->rbuf[pos++] = h[hl + k]; }
            t->r_len += take; t->rcv_nxt += take;
            if ((fl & 0x01u) && take == dlen) { t->rcv_nxt += 1u; t->peer_fin = 1; if (t->state == T_OPEN) t->state = T_PEERFIN; }
        }
        tcp_seg(t, t->snd_nxt, 0x10, 0, 0);                  /* ack (or duplicate ack) */
    }
    if (t->fin_sent && t->fin_acked && t->peer_fin) t->state = T_DONE;
    tcp_output(t);
}
static void tcp_tick(void)
{
    unsigned i;
    for (i = 0; i < TCP_SLOTS; ++i) {
        tcb_t *t = &tcbs[i];
        int outstanding;
        if (t->state == T_FREE) continue;
        if (t->close_req && (t->state == T_DONE || t->state == T_ERR ||
                             (t->fin_acked && now() - t->rto_at > 4u * hz) || now() - t->born > 120u * hz)) {
            t->state = T_FREE; continue;
        }
        if (t->state == T_DONE || t->state == T_ERR) continue;
        if (t->passive && !t->accepted && now() - t->born > 30u * hz) { t->state = T_FREE; continue; }
        outstanding = t->state == T_SYN || t->state == T_SYNRCV || t->snd_nxt != t->snd_una || (t->fin_sent && !t->fin_acked);
        if (outstanding && (int32_t)(now() - t->rto_at) >= 0) {
            if (++t->tries > 8u) { t->state = (t->passive && !t->accepted) ? T_FREE : T_ERR; continue; }
            ++stats[3];
            if (t->state == T_SYN || t->state == T_SYNRCV) t->snd_nxt = t->iss;
            else { t->snd_nxt = t->snd_una; if (t->fin_sent && !t->fin_acked) t->fin_sent = 0; }
            t->rto *= 2u; if (t->rto > 8u * hz) t->rto = 8u * hz;
            t->rto_at = now() + t->rto;
            tcp_output(t);
        }
    }
}
static tcb_t *tcb_of(int h) { return h >= 1 && (unsigned)h <= TCP_SLOTS && tcbs[h - 1].state != T_FREE ? &tcbs[h - 1] : 0; }
static int net_tcp_open(uint32_t ip, uint16_t port)
{
    unsigned i;
    tcb_t *t;
    if (!my_ip) return -2;
    for (i = 0; i < TCP_SLOTS && tcbs[i].state != T_FREE; ++i) {}
    if (i == TCP_SLOTS) return -3;
    t = &tcbs[i];
    {   uint8_t *sb = t->sbuf, *rb = t->rbuf;
        mzero(t, sizeof *t);
        t->sbuf = sb; t->rbuf = rb; }
    t->rip = ip; t->rport = port; t->lport = next_port++;
    if (next_port > 65000u) next_port = 49200;
    t->iss = now() * 2654435761u + ((uint32_t)i << 24) + (uint32_t)t->lport;
    t->snd_una = t->snd_nxt = t->iss; t->mss = 536; t->peer_wnd = 1460;
    t->rto = hz; t->born = now(); t->state = T_SYN;
    tcp_output(t);
    return (int)i + 1;
}
static int net_tcp_state(int h)
{
    tcb_t *t = tcb_of(h);
    if (!t) return KNET_TCP_CLOSED;
    switch (t->state) {
    case T_SYN: case T_SYNRCV: return KNET_TCP_CONNECTING;
    case T_OPEN: return KNET_TCP_OPEN;
    case T_PEERFIN: return KNET_TCP_PEER_CLOSED;
    case T_ERR: return KNET_TCP_ERROR;
    default: return t->r_len ? KNET_TCP_PEER_CLOSED : KNET_TCP_CLOSED;
    }
}
static int32_t net_tcp_send(int h, const void *data, uint32_t len)
{
    tcb_t *t = tcb_of(h);
    uint32_t take;
    if (!t || t->close_req) return -1;
    if (t->state == T_ERR) return -1;
    if (t->state == T_SYN || t->state == T_SYNRCV) return 0;
    take = SBUF - t->s_len; if (take > len) take = len;
    mcopy(t->sbuf + t->s_len, data, take);
    t->s_len += take;
    tcp_output(t);
    return (int32_t)take;
}
static int32_t net_tcp_recv(int h, void *data, uint32_t cap)
{
    tcb_t *t = tcb_of(h);
    uint32_t take, k;
    uint8_t *d = data;
    int was_small;
    if (!t) return -1;
    take = t->r_len < cap ? t->r_len : cap;
    for (k = 0; k < take; ++k) { d[k] = t->rbuf[t->r_head++]; if (t->r_head >= RBUF) t->r_head = 0; }
    was_small = t->last_wnd < 2920u;
    t->r_len -= take;
    if (take && was_small && RBUF - t->r_len >= 2920u && (t->state == T_OPEN || t->state == T_PEERFIN))
        tcp_seg(t, t->snd_nxt, 0x10, 0, 0);                  /* window update */
    if (!take && (t->state == T_ERR)) return -1;
    if (!take && (t->state == T_PEERFIN || t->state == T_DONE)) return -1;
    return (int32_t)take;
}
static void net_tcp_close(int h)
{
    tcb_t *t;
    if (h >= 100 && h < 100 + (int)LISTENERS) { listen_port[h - 100] = 0; return; }
    t = tcb_of(h);
    if (!t) return;
    t->close_req = 1;
    if (t->state == T_SYN || t->state == T_ERR) { t->state = T_FREE; return; }
    tcp_output(t);
}

static int net_tcp_listen(uint16_t port)
{
    unsigned l;
    if (!port) return -1;
    for (l = 0; l < LISTENERS; ++l) if (listen_port[l] == port) return -2;
    for (l = 0; l < LISTENERS && listen_port[l]; ++l) {}
    if (l == LISTENERS) return -3;
    listen_port[l] = port;
    return 100 + (int)l;
}
static int net_tcp_accept(int lh)
{
    unsigned i;
    if (lh < 100 || lh >= 100 + (int)LISTENERS || !listen_port[lh - 100]) return -1;
    for (i = 0; i < TCP_SLOTS; ++i) {
        tcb_t *t = &tcbs[i];
        if (t->passive && !t->accepted && t->lport == listen_port[lh - 100] &&
            (t->state == T_OPEN || t->state == T_PEERFIN)) { t->accepted = 1; t->born = now(); return (int)i + 1; }
    }
    return 0;
}

/* --- NetBIOS name service: answer "who is HOSTNAME" (UDP 137) ------------------ */
static void nbns_input(uint32_t src, unsigned sport, const uint8_t *d, unsigned n)
{
    uint8_t *o = UDPDATA;
    char want[16];
    unsigned i, hl = 0;
    if (n < 50u || (d[2] & 0xf8u) != 0 || g16(d + 4) != 1u || d[12] != 32u) return;   /* query, 1 question */
    for (i = 0; i < 16u; ++i) want[i] = (char)(((d[13 + 2 * i] - 'A') << 4) | (d[14 + 2 * i] - 'A'));
    while (cfg_host[hl] && hl < 15u) ++hl;
    if (!hl || !my_ip) return;
    for (i = 0; i < 15u; ++i) {
        char c = i < hl ? cfg_host[i] : ' ';
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (want[i] != c) return;
    }
    if (want[15] != 0x00 && want[15] != 0x20) return;          /* workstation / file server */
    mcopy(o, d, 2); p16(o + 2, 0x8500); p16(o + 4, 0); p16(o + 6, 1); p16(o + 8, 0); p16(o + 10, 0);
    mcopy(o + 12, d + 12, 34);                                  /* the name */
    p16(o + 46, 0x0020); p16(o + 48, 1); p32(o + 50, 300000u); p16(o + 54, 6); p16(o + 56, 0); p32(o + 58, my_ip);
    /* udp_send writes the UDP header in front of UDPDATA */
    (void)udp_send(137, src, sport, 62);
}

/* --- input dispatch ---------------------------------------------------------- */
static void ip_input(const uint8_t *p, unsigned n)
{
    unsigned hl, total, proto;
    uint32_t src, dst;
    if (n < 20u || (p[0] >> 4) != 4) return;
    hl = (p[0] & 15u) * 4u; total = g16(p + 2);
    if (hl < 20u || total < hl || total > n) return;
    if (g16(p + 6) & 0x3fffu) return;                        /* fragments: not supported */
    if (csum_fold(csum_add(0, p, hl)) != 0) return;
    src = g32(p + 12); dst = g32(p + 16); proto = p[9];
    if (my_ip && dst != my_ip && dst != 0xffffffffu && dst != (my_ip | ~my_mask)) return;
    p += hl; n = total - hl;
    switch (proto) {
    case 1: icmp_input(src, p, n); break;
    case 6: if (my_ip) tcp_input(src, p, n); break;
    case 17:
        if (n < 8u) break;
        if (g16(p + 2) == 68) dhcp_input(p + 8, n - 8u);
        else if (g16(p + 2) == 1053 && g16(p) == 53) dns_input(p + 8, n - 8u);
        else if (g16(p + 2) == 137) nbns_input(src, g16(p), p + 8, n - 8u);
        break;
    }
}
static void eth_input(const uint8_t *f, unsigned n)
{
    unsigned type;
    if (n < 14u) return;
    ++stats[1];
    type = g16(f + 12);
    if (type == 0x0806) arp_input(f + 14, n - 14u);
    else if (type == 0x0800) ip_input(f + 14, n - 14u);
}
static void ne_receive_all(void)
{
    unsigned guard;
    unsigned isr = rd(P0_ISR);
    if (isr & 0x10u) {                                      /* ring overrun: drop everything */
        ++stats[4];
        wr(CR, 0x21); wr(P0_RBCR0, 0); wr(P0_RBCR1, 0);
        wr(P0_TCR, 0x02); wr(CR, 0x22);
        wr(P0_BNRY, RX_START); wr(CR, 0x62); wr(P1_CURR, RX_START + 1); wr(CR, 0x22);
        wr(P0_ISR, 0x10); wr(P0_TCR, 0x00);
        return;
    }
    if (isr & 0x0au) wr(P0_ISR, isr & 0x0au);                /* PTX / TXE */
    for (guard = 0; guard < 24u; ++guard) {
        unsigned curr, next, len;
        uint8_t hdr[4];
        wr(CR, 0x62); curr = rd(P1_CURR); wr(CR, 0x22);
        next = rd(P0_BNRY) + 1u; if (next >= RX_STOP) next = RX_START;
        if (next == curr) break;
        ne_dma_read(next << 8, hdr, 4);
        len = (unsigned)hdr[2] | (unsigned)hdr[3] << 8;
        if (hdr[1] < RX_START || hdr[1] >= RX_STOP || len < 64u || len > 1522u) {
            ++stats[2];                                     /* corrupt header: skip to CURR */
            wr(P0_BNRY, curr == RX_START ? RX_STOP - 1u : curr - 1u);
            break;
        }
        len -= 4u; if (len > 1514u) len = 1514u;
        ne_dma_read((next << 8) + 4u, rxf, len);
        wr(P0_BNRY, hdr[1] == RX_START ? RX_STOP - 1u : hdr[1] - 1u);
        eth_input(rxf, len);
    }
    wr(P0_ISR, 0x05);                                       /* PRX, RXE */
}

/* --- service ----------------------------------------------------------------- */
static uint32_t last_tick;
static void net_poll(void)
{
    /* TIMER.SYS counts only when polled: callers that wait in a loop on
       net->poll() (SMB.SYS, the self-test) keep the clock running this way */
    if (timer && timer->poll) (void)timer->poll();
    if (!present) return;
    if (rd(P0_ISR) & 0x15u) ne_receive_all();
    else {
        /* CURR may move without ISR on some boards: check the ring every tick */
        uint32_t t = now();
        if (t != last_tick) ne_receive_all();
    }
    if (now() != last_tick) { last_tick = now(); dhcp_tick(); tcp_tick(); }
}
static int net_status(kernel_net_status_t *s)
{
    if (!s) return 0;
    mcopy(s->mac, mac, 6); s->link = present; s->dhcp = dhcp_state;
    s->ip = my_ip; s->mask = my_mask; s->gw = my_gw; s->dns = my_dns;
    return 1;
}

/* --- configuration: \SYSTEM\NET.CFG ------------------------------------------- */
static uint32_t cfg_parse_ip(const char *v, unsigned n)
{
    uint32_t ip = 0, part = 0; unsigned i, dots = 0, digits = 0;
    for (i = 0; i < n; ++i) {
        char c = v[i];
        if (c >= '0' && c <= '9') { part = part * 10u + (uint32_t)(c - '0'); if (part > 255u || ++digits > 3u) return 0; }
        else if (c == '.' && digits && dots < 3u) { ip = ip << 8 | part; part = 0; digits = 0; ++dots; }
        else if (c == ' ' || c == '\t') continue;
        else return 0;
    }
    if (dots != 3u || !digits) return 0;
    return ip << 8 | part;
}
static void load_config(void)
{
    static const char name[11] = {'N','E','T',' ',' ',' ',' ',' ','C','F','G'};
    static char text[512];
    uint32_t size = 0, i = 0;
    cfg_dhcp = 1; cfg_ip = cfg_mask = cfg_gw = cfg_dns = 0;
    if (!kapi || !kapi->system_file_size || !kapi->load_system_file) return;
    if (!kapi->system_file_size(name, &size) || !size || size >= sizeof text) return;
    if (!kapi->load_system_file(name, text, sizeof text - 1u, &size)) return;
    while (i < size) {
        uint32_t a = i, eq = 0, e, kl, vl;
        const char *k, *v;
        while (i < size && text[i] != '\n' && text[i] != '\r') { if (!eq && text[i] == '=') eq = i; ++i; }
        e = i;
        while (i < size && (text[i] == '\n' || text[i] == '\r')) ++i;
        if (!eq || text[a] == '#' || text[a] == ';') continue;
        k = text + a; kl = eq - a; v = text + eq + 1; vl = e - eq - 1;
        while (kl && k[kl - 1] == ' ') --kl;
        while (vl && (*v == ' ')) { ++v; --vl; }
        while (vl && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) --vl;
        if (kl == 4 && k[0] == 'D' && k[1] == 'H') cfg_dhcp = (uint8_t)(vl && v[0] != '0' && v[0] != 'N' && v[0] != 'n');
        else if (kl == 2 && k[0] == 'I' && k[1] == 'P') cfg_ip = cfg_parse_ip(v, vl);
        else if (kl == 4 && k[0] == 'M') cfg_mask = cfg_parse_ip(v, vl);
        else if (kl == 2 && k[0] == 'G') cfg_gw = cfg_parse_ip(v, vl);
        else if (kl == 3 && k[0] == 'D' && k[1] == 'N') cfg_dns = cfg_parse_ip(v, vl);
        else if (kl == 8 && k[0] == 'H') {
            unsigned j, o = 0;
            for (j = 0; j < vl && o < 15u; ++j) {
                char c = v[j];
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-') cfg_host[o++] = c;
            }
            if (o) cfg_host[o] = 0;
        }
    }
    if (!cfg_dhcp && !cfg_ip) cfg_dhcp = 1;         /* static without an address: fall back to DHCP */
}
static void apply_config(void)
{
    unsigned i;
    for (i = 0; i < 8u; ++i) arp[i].ip = 0;          /* new network: forget the neighbours */
    if (cfg_dhcp) {
        my_ip = 0; my_mask = 0; my_gw = 0; my_dns = cfg_dns;
        dhcp_xid += 0x10001u; dhcp_state = 1;
        if (present) dhcp_send(1);
    } else {
        dhcp_state = 0;
        my_ip = cfg_ip; my_mask = cfg_mask ? cfg_mask : 0xffffff00u; my_gw = cfg_gw; my_dns = cfg_dns;
    }
    svc.dhcp_enabled = cfg_dhcp;
}
static int net_reload(void) { load_config(); apply_config(); return 1; }

int net_module_main(const kernel_module_api_t *api)
{
    if (!api || api->magic != KERNEL_MODULE_API_MAGIC || !api->register_service || !api->find_service)
        return 0;
    kapi = api;
    timer = (const kernel_timer_service_t *)api->find_service(KERNEL_SERVICE_TIMER, KERNEL_TIMER_VERSION);
    if (!timer || !timer->ticks) return 0;
    {   unsigned i;
        uint8_t *mem = (uint8_t *)api->alloc(TCP_SLOTS * (SBUF + RBUF), 16u, 0x010bu, 3u, 1);
        if (!mem) return 0;
        for (i = 0; i < TCP_SLOTS; ++i) { tcbs[i].sbuf = mem; mem += SBUF; tcbs[i].rbuf = mem; mem += RBUF; } }
    if (timer->frequency_hz) hz = timer->frequency_hz;
    if (!ne_init()) return 0;
    present = 1;
    dhcp_xid = 0x41544f00u ^ ((uint32_t)mac[4] << 8 | mac[5]) ^ now();
    load_config();
    apply_config();
    svc.magic = KERNEL_NET_MAGIC;
    svc.version = KERNEL_NET_VERSION;
    svc.size = (uint16_t)sizeof(svc);
    svc.poll = net_poll;
    svc.status = net_status;
    svc.tcp_open = net_tcp_open;
    svc.tcp_state = net_tcp_state;
    svc.tcp_send = net_tcp_send;
    svc.tcp_recv = net_tcp_recv;
    svc.tcp_close = net_tcp_close;
    svc.dns_lookup = net_dns_lookup;
    svc.ping = net_ping;
    svc.stats = stats;
    svc.name = "NETUSBEE RTL8019";
    svc.ticks_per_second = hz;
    svc.reload = net_reload;
    svc.hostname = cfg_host;
    svc.dhcp_enabled = cfg_dhcp;
    svc.tcp_listen = net_tcp_listen;
    svc.tcp_accept = net_tcp_accept;
    return api->register_service(KERNEL_SERVICE_NET, KERNEL_NET_VERSION, &svc);
}
