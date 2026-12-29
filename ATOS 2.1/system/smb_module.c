/* SMB.SYS - SMB2 client for drive N: (29.12.2026).
 *
 * Transport: TCP from NET.SYS (direct SMB on port 445, or the PORT= of the
 * configuration).  Dialects 2.0.2 and 2.1; logon SPNEGO + NTLMv2 (user,
 * password, domain; empty domain = the server's NetBIOS domain); every request
 * after the logon is signed with HMAC-SHA256 of the session key, so servers
 * that require signing (Windows 11 24H2) accept it.  SMB 3 encryption is not
 * supported.
 *
 * Configuration: \SYSTEM\SMB.CFG, lines KEY=VALUE:
 *   SERVER=192.168.1.10   (or a name for DNS)   PORT=445
 *   SHARE=atari           USER=jan   PASSWORD=...   DOMAIN=
 *
 * Names: ATOS sees 8.3.  A listing shows the server's short name when it has
 * one, the long name when it already fits 8.3, otherwise NAME~N.EXT made here
 * (remembered so that opening it finds the long name again).
 *
 * Position independent, 68020+, no initialised pointer tables. */
#include "kernel_module.h"
#include "kernel_timer.h"
#include "kernel_net_service.h"
#include "kernel_netfs.h"
#include "smb_crypto.h"

int smb_module_main(const kernel_module_api_t *api);

static const kernel_module_api_t *kapi;
static const kernel_net_service_t *net;
static const kernel_timer_service_t *timer;
static kernel_netfs_service_t svc;
static uint32_t stats[5];
static uint32_t hz = 50u;

/* --- configuration --------------------------------------------------------- */
static char cfg_server[48], cfg_share[48], cfg_user[48], cfg_pass[48], cfg_domain[48];
static uint16_t cfg_port = 445;

/* --- helpers ------------------------------------------------------------------ */
static void mcopy(void *d, const void *s, uint32_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; }
static void mzero(void *d, uint32_t n) { uint8_t *a = d; while (n--) *a++ = 0; }
static uint16_t l16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t l32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void s16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void s32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static char upc(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
static uint32_t now(void) { return timer->ticks(); }
/* ASCII -> UTF-16LE; '/' becomes '\'.  Returns bytes written. */
static uint32_t to_u16(uint8_t *o, const char *s, int upper)
{
    uint32_t n = 0;
    for (; *s; ++s) { char c = *s == '/' ? '\\' : *s; if (upper) c = upc(c); o[n++] = (uint8_t)c; o[n++] = 0; }
    return n;
}

/* --- connection state -------------------------------------------------------- */
static int sock;                          /* NET.SYS TCP handle, 0 = none */
static uint8_t connected;
static uint16_t dialect;
static uint32_t tree_id;
static uint8_t session_id[8];
static uint8_t sign_key[16];
static uint8_t signing;
static uint32_t msg_lo, msg_hi;           /* MessageId */
static uint32_t max_io = 65536u;
static uint8_t *tx, *rx;                  /* 69 KB each, kernel memory */
#define IOBUF (65536u + 4096u)
static uint32_t rx_len;
static uint32_t last_status;

/* blocking TCP helpers with a timeout (the kernel waits, as for a disk) */
static int tcp_write_all(const uint8_t *p, uint32_t n)
{
    uint32_t t0 = now();
    while (n) {
        int32_t r;
        net->poll();
        r = net->tcp_send(sock, p, n);
        if (r < 0) return 0;
        if (r) { p += r; n -= (uint32_t)r; t0 = now(); }
        else if (now() - t0 > 15u * hz) return 0;
    }
    return 1;
}
static int tcp_read_all(uint8_t *p, uint32_t n)
{
    uint32_t t0 = now();
    while (n) {
        int32_t r;
        net->poll();
        r = net->tcp_recv(sock, p, n);
        if (r < 0) return 0;
        if (r) { p += r; n -= (uint32_t)r; t0 = now(); }
        else if (now() - t0 > 20u * hz) return 0;
    }
    return 1;
}
static void drop(void)
{
    if (sock) net->tcp_close(sock);
    sock = 0; connected = 0; tree_id = 0; signing = 0;
    mzero(session_id, 8);
}

/* --- SMB2 messages ------------------------------------------------------------- */
#define ST_OK 0x00000000u
#define ST_MORE 0xc0000016u
#define ST_EOF 0xc0000011u
#define ST_NO_MORE_FILES 0x80000006u
#define ST_NOT_FOUND 0xc0000034u
#define ST_PATH_NOT_FOUND 0xc000003au
#define ST_NO_SUCH_FILE 0xc000000fu
#define ST_COLLISION 0xc0000035u
#define ST_NOT_EMPTY 0xc0000101u
#define ST_BAD_NAME 0xc0000033u
#define ST_PENDING 0x00000103u
#define ST_NOT_DIR 0xc0000103u
#define ST_IS_DIR 0xc00000bau
#define HDR 64u
/* Body at tx + 4 + 64; returns pointer to the body. */
static uint8_t *msg_begin(unsigned cmd)
{
    uint8_t *h = tx + 4;
    mzero(h, HDR + 128u);
    h[0] = 0xfe; h[1] = 'S'; h[2] = 'M'; h[3] = 'B';
    s16(h + 4, 64);
    s16(h + 6, dialect >= 0x0210u ? 1u : 0u);            /* CreditCharge */
    s16(h + 12, cmd);
    s16(h + 14, 16);                                      /* CreditRequest */
    s32(h + 24, msg_lo); s32(h + 28, msg_hi);
    s32(h + 36, tree_id);
    mcopy(h + 40, session_id, 8);
    return h + HDR;
}
/* Send header + body_len, wait for the matching response.  Returns 1 and sets
   last_status, body at rx + 64, rx_len = SMB2 length; 0 on a transport error. */
static int transact(uint32_t body_len)
{
    uint8_t *h = tx + 4;
    uint32_t total = HDR + body_len, want_lo = msg_lo, want_hi = msg_hi;
    if (++msg_lo == 0) ++msg_hi;
    if (signing) {
        uint8_t mac[32];
        s32(h + 16, l32(h + 16) | 0x00000008u);           /* SMB2_FLAGS_SIGNED */
        mzero(h + 48, 16);
        smb_hmac_sha256(sign_key, h, total, mac);
        mcopy(h + 48, mac, 16);
    }
    tx[0] = 0; tx[1] = (uint8_t)(total >> 16); tx[2] = (uint8_t)(total >> 8); tx[3] = (uint8_t)total;
    if (!tcp_write_all(tx, total + 4u)) { drop(); return 0; }
    for (;;) {
        uint8_t nb[4];
        uint32_t n;
        if (!tcp_read_all(nb, 4)) { drop(); return 0; }
        rx_len = (uint32_t)nb[1] << 16 | (uint32_t)nb[2] << 8 | nb[3];
        if (rx_len < HDR || rx_len > IOBUF) { drop(); return 0; }
        if (!tcp_read_all(rx, rx_len)) { drop(); return 0; }
        if (rx[0] != 0xfe || rx[1] != 'S') { drop(); return 0; }
        last_status = l32(rx + 8);
        if (l32(rx + 24) != want_lo || l32(rx + 28) != want_hi) continue;   /* not ours */
        if (last_status == ST_PENDING && (l32(rx + 16) & 2u)) continue;    /* interim (async) */
        if (signing && (l32(rx + 16) & 8u)) {                               /* signed reply: check it */
            uint8_t mac[32], got[16];
            mcopy(got, rx + 48, 16); mzero(rx + 48, 16);
            smb_hmac_sha256(sign_key, rx, rx_len, mac);
            mcopy(rx + 48, got, 16);
            for (n = 0; n < 16u && mac[n] == got[n]; ++n) {}
            if (n != 16u) { stats[1]++; drop(); return 0; }
        }
        stats[0]++;
        return 1;
    }
}

/* --- SPNEGO / NTLMSSP ------------------------------------------------------------ */
static uint32_t der_len(uint8_t *o, uint32_t n)
{
    if (n < 128u) { o[0] = (uint8_t)n; return 1; }
    if (n < 256u) { o[0] = 0x81; o[1] = (uint8_t)n; return 2; }
    o[0] = 0x82; o[1] = (uint8_t)(n >> 8); o[2] = (uint8_t)n; return 3;
}
/* wraps inner (already at o + reserve) in tag + length; returns total length */
static uint32_t der_wrap(uint8_t *o, uint8_t tag, const uint8_t *inner, uint32_t n)
{
    static uint8_t tmp[1600];
    uint8_t lb[3]; uint32_t k = der_len(lb, n), i;
    if (n > sizeof tmp) return 0;
    for (i = 0; i < n; ++i) tmp[i] = inner[i];
    o[0] = tag; for (i = 0; i < k; ++i) o[1 + i] = lb[i];
    for (i = 0; i < n; ++i) o[1 + k + i] = tmp[i];
    return 1u + k + n;
}
static const uint8_t oid_spnego[8] = {0x06, 0x06, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x02};
static const uint8_t oid_ntlm[12] = {0x06, 0x0a, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x02, 0x02, 0x0a};
static uint32_t spnego_init(uint8_t *o, const uint8_t *tok, uint32_t n)
{
    static uint8_t a[1600], b[1600];
    uint32_t k, m;
    k = der_wrap(a, 0x04, tok, n);                 /* OCTET STRING */
    k = der_wrap(b, 0xa2, a, k);                   /* [2] mechToken */
    mcopy(a, oid_ntlm, 12); m = der_wrap(a + 100, 0x30, a, 12);   /* SEQUENCE OF OID */
    m = der_wrap(a + 200, 0xa0, a + 100, m);       /* [0] mechTypes */
    mcopy(a + 200 + m, b, k); m += k;
    k = der_wrap(b, 0x30, a + 200, m);             /* NegTokenInit SEQUENCE */
    k = der_wrap(a, 0xa0, b, k);                   /* [0] */
    mcopy(b, oid_spnego, 8); mcopy(b + 8, a, k);
    return der_wrap(o, 0x60, b, 8 + k);            /* [APPLICATION 0] */
}
static uint32_t spnego_resp(uint8_t *o, const uint8_t *tok, uint32_t n)
{
    static uint8_t a[1600];
    uint32_t k;
    k = der_wrap(o, 0x04, tok, n);
    k = der_wrap(a, 0xa2, o, k);                   /* [2] responseToken */
    k = der_wrap(o, 0x30, a, k);
    k = der_wrap(a, 0xa1, o, k);                   /* NegTokenResp */
    mcopy(o, a, k);
    return k;
}
static const uint8_t *find_ntlmssp(const uint8_t *p, uint32_t n)
{
    uint32_t i;
    for (i = 0; i + 8u <= n; ++i)
        if (p[i] == 'N' && p[i + 1] == 'T' && p[i + 2] == 'L' && p[i + 3] == 'M' && p[i + 4] == 'S' &&
            p[i + 5] == 'S' && p[i + 6] == 'P' && p[i + 7] == 0) return p + i;
    return 0;
}
#define NTLM_FLAGS 0xa0888215u   /* 56|128|TARGET_INFO|EXT_SEC|ALWAYS_SIGN|NTLM|SIGN|REQUEST_TARGET|UNICODE */

static int session_setup(void)
{
    static uint8_t tok[1200], nb[1100];
    uint8_t *b, nt_hash[16], v2[16], proof[16], cchal[8], schal[8], stamp[8];
    const uint8_t *ch, *ti = 0;
    uint32_t n, k, til = 0, i, ulen, dlen;
    char dom[48];
    /* 1. NEGOTIATE message */
    mzero(tok, 32);
    mcopy(tok, "NTLMSSP", 8); s32(tok + 8, 1); s32(tok + 12, NTLM_FLAGS);
    n = spnego_init(nb, tok, 32);
    b = msg_begin(1);
    s16(b, 25); b[2] = 0; b[3] = 1;                       /* SecurityMode: signing enabled */
    s16(b + 12, HDR + 24); s16(b + 14, n);
    mcopy(b + 24, nb, n);
    if (!transact(24 + n) || last_status != ST_MORE) return 0;
    mcopy(session_id, rx + 40, 8);
    k = l16(rx + HDR + 4); n = l16(rx + HDR + 6);
    if (k + n > rx_len) return 0;
    ch = find_ntlmssp(rx + k, n);
    if (!ch || l32(ch + 8) != 2) return 0;
    mcopy(schal, ch + 24, 8);
    til = l16(ch + 40); ti = ch + l32(ch + 44);
    if (ti + til > rx + rx_len || til > 600u) return 0;
    /* timestamp and NetBIOS domain from the target info */
    mzero(stamp, 8); dom[0] = 0;
    for (i = 0; i + 4u <= til; ) {
        uint32_t id = l16(ti + i), len = l16(ti + i + 2);
        if (!id) break;
        if (id == 7 && len == 8) mcopy(stamp, ti + i + 4, 8);
        if (id == 2 && !cfg_domain[0] && len / 2u < sizeof dom) {
            uint32_t j; for (j = 0; j < len / 2u; ++j) dom[j] = (char)ti[i + 4 + 2 * j]; dom[j] = 0;
        }
        i += 4u + len;
    }
    if (cfg_domain[0]) { for (i = 0; cfg_domain[i]; ++i) dom[i] = cfg_domain[i]; dom[i] = 0; }
    /* NTLMv2 */
    n = to_u16(nb, cfg_pass, 0); smb_md4(nb, n, nt_hash);
    n = to_u16(nb, cfg_user, 1); n += to_u16(nb + n, dom, 0);
    smb_hmac_md5(nt_hash, 16, nb, n, 0, 0, v2);
    for (i = 0; i < 8u; ++i) cchal[i] = (uint8_t)(now() * 37u + i * 101u + schal[i]);
    /* temp = 01 01 0000 00000000 stamp cchal 00000000 targetinfo 00000000 */
    mzero(nb, 28);
    nb[0] = 1; nb[1] = 1; mcopy(nb + 8, stamp, 8); mcopy(nb + 16, cchal, 8);
    mcopy(nb + 28, ti, til); mzero(nb + 28 + til, 4);
    k = 32u + til;                                        /* temp length */
    smb_hmac_md5(v2, 16, schal, 8, nb, k, proof);
    smb_hmac_md5(v2, 16, proof, 16, 0, 0, sign_key);      /* SessionBaseKey = signing key */
    /* 3. AUTHENTICATE message: 64-byte header, payload LM(24) NT(16+temp) domain user workstation */
    mzero(tok, 64);
    mcopy(tok, "NTLMSSP", 8); s32(tok + 8, 3); s32(tok + 60, NTLM_FLAGS & ~0x00000004u);
    n = 64;
    s16(tok + 12, 24); s16(tok + 14, 24); s32(tok + 16, n); mzero(tok + n, 24); n += 24;   /* LMv2: zeros */
    s16(tok + 20, 16 + k); s16(tok + 22, 16 + k); s32(tok + 24, n);
    mcopy(tok + n, proof, 16); mcopy(tok + n + 16, nb, k); n += 16 + k;
    dlen = to_u16(tok + n, dom, 0); s16(tok + 28, dlen); s16(tok + 30, dlen); s32(tok + 32, n); n += dlen;
    ulen = to_u16(tok + n, cfg_user, 0); s16(tok + 36, ulen); s16(tok + 38, ulen); s32(tok + 40, n); n += ulen;
    k = to_u16(tok + n, "ATARI", 0); s16(tok + 44, k); s16(tok + 46, k); s32(tok + 48, n); n += k;
    s16(tok + 52, 0); s16(tok + 54, 0); s32(tok + 56, n);                                    /* no session key exchange */
    k = spnego_resp(nb, tok, n);
    b = msg_begin(1);
    s16(b, 25); b[3] = 1; s16(b + 12, HDR + 24); s16(b + 14, k);
    mcopy(b + 24, nb, k);
    if (!transact(24 + k) || last_status != ST_OK) return 0;
    signing = 1;
    return 1;
}

static int connect_share(void)
{
    uint32_t ip = 0, t0, n;
    uint8_t *b;
    int r;
    if (connected) return 1;
    drop();
    if (!cfg_server[0] || !cfg_share[0]) return 0;
    t0 = now();
    while ((r = net->dns_lookup(cfg_server, &ip)) == 0 && now() - t0 < 10u * hz) net->poll();
    if (r != 1) return 0;
    sock = net->tcp_open(ip, cfg_port);
    if (sock <= 0) { sock = 0; return 0; }
    t0 = now();
    while (net->tcp_state(sock) == KNET_TCP_CONNECTING && now() - t0 < 10u * hz) net->poll();
    if (net->tcp_state(sock) != KNET_TCP_OPEN) { drop(); return 0; }
    msg_lo = msg_hi = 0; dialect = 0; tree_id = 0; signing = 0; mzero(session_id, 8);
    /* NEGOTIATE */
    b = msg_begin(0);
    s16(b, 36); s16(b + 2, 2); s16(b + 4, 1);                /* 2 dialects, signing enabled */
    for (n = 0; n < 16u; ++n) b[12 + n] = (uint8_t)(0x41 + n);   /* ClientGuid */
    s16(b + 36, 0x0202); s16(b + 38, 0x0210);
    if (!transact(40) || last_status != ST_OK) { drop(); return 0; }
    dialect = l16(rx + HDR + 4);
    if (dialect != 0x0202u && dialect != 0x0210u) { drop(); return 0; }
    n = l32(rx + HDR + 32); if (n < max_io) max_io = n;       /* MaxReadSize */
    n = l32(rx + HDR + 36); if (n < max_io) max_io = n;       /* MaxWriteSize */
    if (max_io > 65536u) max_io = 65536u;
    if (max_io < 4096u) max_io = 4096u;
    if (!session_setup()) { drop(); return 0; }
    /* TREE_CONNECT \\server\share */
    b = msg_begin(3);
    n = to_u16(b + 8, "\\\\", 0);
    n += to_u16(b + 8 + n, cfg_server, 0);
    n += to_u16(b + 8 + n, "\\", 0);
    n += to_u16(b + 8 + n, cfg_share, 0);
    s16(b, 9); s16(b + 4, HDR + 8); s16(b + 6, n);
    if (!transact(8 + n) || last_status != ST_OK) { drop(); return 0; }
    tree_id = l32(rx + 36);
    connected = 1; stats[2]++;
    return 1;
}

/* --- names ------------------------------------------------------------------------ */
/* remembered NAME~N.EXT -> long name (per full directory path) */
typedef struct { char dir[64]; char shortn[13]; char longn[96]; } alias_t;
static alias_t aliases[48];
static unsigned alias_next;
static int seq(const char *a, const char *b) { while (*a && *b) if (upc(*a++) != upc(*b++)) return 0; return !*a && !*b; }
/* ATOS path "\A\B~1.TXT" -> SMB path (UTF-16, no leading '\'), long names restored */
static uint32_t smb_path(uint8_t *o, const char *p)
{
    char dir[64], comp[16];
    uint32_t n = 0, d = 0, c;
    unsigned i;
    while (*p == '\\' || *p == '/') ++p;
    dir[0] = 0;
    while (*p) {
        const char *use = comp;
        for (c = 0; *p && *p != '\\' && *p != '/' && c < 15u; ) comp[c++] = *p++;
        comp[c] = 0;
        while (*p == '\\' || *p == '/') ++p;
        for (i = 0; i < 48u; ++i) if (aliases[i].shortn[0] && seq(aliases[i].shortn, comp) && seq(aliases[i].dir, dir)) { use = aliases[i].longn; break; }
        if (n) { o[n++] = '\\'; o[n++] = 0; }
        n += to_u16(o + n, use, 0);
        if (d + c + 2u < sizeof dir) { dir[d++] = '\\'; for (i = 0; i < c; ++i) dir[d++] = upc(comp[i]); dir[d] = 0; }
    }
    return n;
}
static int fits83(const char *s)
{
    unsigned b = 0, e = 0, dot = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c == '.') { if (dot++) return 0; continue; }
        if (c <= ' ' || c == '+' || c == ',' || c == ';' || c == '=' || c == '[' || c == ']' || (unsigned char)c > 126) return 0;
        if (dot) { if (++e > 3u) return 0; } else if (++b > 8u) return 0;
    }
    return b > 0;
}

/* --- file operations ------------------------------------------------------------- */
typedef struct { uint8_t id[16]; uint32_t size, attr, date; } handle_t;
static uint32_t ft_to_dos(const uint8_t *ft);
static int smb_create(const char *path, uint32_t access, uint32_t disposition, uint32_t options, handle_t *h)
{
    uint8_t *b = msg_begin(5);
    uint32_t n = smb_path(b + 56, path);
    s16(b, 57); b[3] = 0; s32(b + 4, 2);                  /* impersonation */
    s32(b + 24, access); s32(b + 28, 0x80);               /* FILE_ATTRIBUTE_NORMAL */
    s32(b + 32, 7); s32(b + 36, disposition); s32(b + 40, options);
    s16(b + 44, HDR + 56); s16(b + 46, n);
    if (!n) { b[56] = 0; b[57] = 0; n = 2; }              /* root: buffer must not be empty */
    if (!transact(56 + n)) return -2;
    if (last_status != ST_OK) return 0;
    b = rx + HDR;
    mcopy(h->id, b + 64, 16);
    h->size = l32(b + 48); h->attr = l32(b + 56); h->date = ft_to_dos(b + 24);
    return 1;
}
static void smb_close(handle_t *h)
{
    uint8_t *b = msg_begin(6);
    s16(b, 24); mcopy(b + 8, h->id, 16);
    (void)transact(24);
}
static int status_err(void)
{
    if (last_status == ST_NOT_FOUND || last_status == ST_PATH_NOT_FOUND || last_status == ST_NO_SUCH_FILE || last_status == ST_BAD_NAME ||
        last_status == ST_NOT_DIR) return -1;
    if (last_status == ST_COLLISION) return -3;
    if (last_status == ST_NOT_EMPTY) return -4;
    return -2;
}
static uint8_t attr_fat(uint32_t a)
{
    return (uint8_t)(a & 0x37u);   /* RO, hidden, system, directory, archive: same bits */
}
/* FILETIME (100 ns since 1601) -> FAT date/time (date << 16 | time), 0 if out of range */
static uint32_t ft_to_dos(const uint8_t *ft)
{
    uint32_t hi = l32(ft + 4), lo = l32(ft), q_hi = 0, q_lo = 0, r = 0, days, secs, y, m, d, i;
    /* 64 / 32 long division by 10^7, bit by bit */
    for (i = 0; i < 64u; ++i) {
        uint32_t bit = i < 32u ? (hi >> (31u - i)) & 1u : (lo >> (63u - i)) & 1u;
        r = (r << 1) | bit;
        q_hi = (q_hi << 1) | (q_lo >> 31); q_lo <<= 1;
        if (r >= 10000000u) { r -= 10000000u; q_lo |= 1u; }
    }
    /* seconds since 1601 -> since 1980-01-01 (11960035200 s = 0x2c8df3580) */
    if (q_hi < 2u || (q_hi == 2u && q_lo < 0xc8df3580u)) return 0;
    { uint32_t borrow = q_lo < 0xc8df3580u ? 1u : 0u; q_lo -= 0xc8df3580u; q_hi -= 2u + borrow; }
    if (q_hi) return 0;
    days = q_lo / 86400u; secs = q_lo % 86400u;
    /* civil from days since 1980-01-01 */
    {
        uint32_t z = days + 3652u + 719468u;   /* 1980-01-01 = day 3652 since 1970 */
        uint32_t era, doe, yoe, doy, mp;
        era = z / 146097u; doe = z - era * 146097u;
        yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
        y = yoe + era * 400u; doy = doe - (365u * yoe + yoe / 4u - yoe / 100u); mp = (5u * doy + 2u) / 153u;
        d = doy - (153u * mp + 2u) / 5u + 1u; m = mp < 10u ? mp + 3u : mp - 9u; if (m <= 2u) ++y;
    }
    if (y < 1980u || y > 2107u) return 0;
    return ((y - 1980u) << 25 | m << 21 | d << 16) | (secs / 3600u) << 11 | ((secs / 60u) % 60u) << 5 | (secs % 60u) / 2u;
}

static int32_t op_stat(knetfs_req_t *q)
{
    handle_t h;
    int r = smb_create(q->path, 0x00100080u, 1, 0, &h);
    if (r <= 0) return r < 0 ? -2 : status_err();
    smb_close(&h);
    q->out0 = (h.attr & 0x10u) ? 0u : h.size; q->out1 = attr_fat(h.attr);
    return 0;
}
static int32_t op_read(knetfs_req_t *q, uint32_t offset, uint8_t *dst, uint32_t count)
{
    handle_t h;
    uint32_t done = 0;
    int r = smb_create(q->path, 0x00120089u, 1, 0x40u, &h);
    if (r <= 0) return r < 0 ? -2 : status_err();
    while (done < count) {
        uint32_t ask = count - done, got, off;
        uint8_t *b;
        if (ask > max_io) ask = max_io;
        b = msg_begin(8);
        s16(b, 49); b[2] = 0x50; s32(b + 4, ask); s32(b + 8, offset + done); s32(b + 12, 0);
        mcopy(b + 16, h.id, 16); s32(b + 32, 1);
        if (!transact(49)) return -2;
        if (last_status == ST_EOF) break;
        if (last_status != ST_OK) { smb_close(&h); return -2; }
        off = rx[HDR + 2]; got = l32(rx + HDR + 4);
        if (off + got > rx_len || got > ask) { smb_close(&h); return -2; }
        mcopy(dst + done, rx + off, got);
        done += got; stats[3] += got;
        if (got < ask) break;
    }
    smb_close(&h);
    return (int32_t)done;
}
static int32_t write_data(handle_t *h, uint32_t offset, const uint8_t *src, uint32_t count)
{
    uint32_t done = 0;
    while (done < count) {
        uint32_t n = count - done;
        uint8_t *b;
        if (n > max_io) n = max_io;
        b = msg_begin(9);
        s16(b, 49); s16(b + 2, HDR + 48); s32(b + 4, n); s32(b + 8, offset + done); s32(b + 12, 0);
        mcopy(b + 16, h->id, 16);
        mcopy(b + 48, src + done, n);
        if (!transact(48 + n)) return -2;
        if (last_status != ST_OK) return -2;
        done += l32(rx + HDR + 4); stats[4] += n;
        if (l32(rx + HDR + 4) != n) return -2;
    }
    return (int32_t)done;
}
static int32_t op_save(knetfs_req_t *q, int create_only)
{
    handle_t h;
    int32_t r;
    int k = smb_create(q->path, 0x0012019fu, create_only ? 2u : 5u, 0x40u, &h);
    if (k <= 0) return k < 0 ? -2 : status_err();
    r = create_only ? 0 : write_data(&h, 0, (const uint8_t *)(uintptr_t)q->buf, q->a2);
    smb_close(&h);
    return r < 0 ? r : 0;
}
static int32_t op_write_at(knetfs_req_t *q)
{
    handle_t h;
    int32_t r;
    int k = smb_create(q->path, 0x0012019fu, 1, 0x40u, &h);
    if (k <= 0) return k < 0 ? -2 : status_err();
    if (q->a1 >= h.size) r = 0;
    else {
        uint32_t n = q->a2;
        if (n > h.size - q->a1) n = h.size - q->a1;           /* inside the file only, like FAT */
        r = write_data(&h, q->a1, (const uint8_t *)(uintptr_t)q->buf, n);
    }
    smb_close(&h);
    return r;
}
static int32_t op_mkdir(knetfs_req_t *q)
{
    handle_t h;
    int k = smb_create(q->path, 0x00100081u, 2, 0x01u, &h);
    if (k <= 0) return k < 0 ? -2 : status_err();
    smb_close(&h);
    return 0;
}
static int set_info(handle_t *h, unsigned klass, const uint8_t *data, uint32_t n)
{
    uint8_t *b = msg_begin(0x11);
    s16(b, 33); b[2] = 1; b[3] = (uint8_t)klass; s32(b + 4, n); s16(b + 8, HDR + 32);
    mcopy(b + 16, h->id, 16); mcopy(b + 32, data, n);
    if (!transact(32 + n)) return -2;
    return last_status == ST_OK ? 0 : status_err();
}
static int32_t op_delete(knetfs_req_t *q)
{
    handle_t h;
    uint8_t one = 1;
    int r, k = smb_create(q->path, 0x00110080u, 1, 0, &h);  /* DELETE | READ_ATTRIBUTES | SYNCHRONIZE */
    if (k <= 0) return k < 0 ? -2 : status_err();
    r = set_info(&h, 0x0d, &one, 1);                         /* FileDispositionInformation */
    smb_close(&h);
    return r;
}
static int32_t op_move(knetfs_req_t *q)
{
    static uint8_t info[300];
    handle_t h;
    uint32_t n;
    int r, k = smb_create(q->path, 0x00110080u, 1, 0, &h);
    if (k <= 0) return k < 0 ? -2 : status_err();
    mzero(info, 20);
    n = smb_path(info + 20, q->path2);
    s32(info + 16, n);
    r = set_info(&h, 0x0a, info, 20 + n);                    /* FileRenameInformation */
    smb_close(&h);
    return r;
}
static int32_t op_list(knetfs_req_t *q)
{
    static char dirkey[64];
    handle_t h;
    uint32_t total = 0, put = 0, first = 1, mangled = 0;
    uint8_t *page = (uint8_t *)(uintptr_t)q->buf;
    int k = smb_create(q->path, 0x00100081u, 1, 0x01u, &h);
    if (k <= 0) return k < 0 ? -2 : status_err();
    if (!(h.attr & 0x10u)) { smb_close(&h); return -1; }
    { const char *p = q->path; unsigned d = 0; while (*p == '\\' || *p == '/') ++p;
      if (*p) { dirkey[d++] = '\\'; while (*p && d < 63u) { dirkey[d++] = upc(*p == '/' ? '\\' : *p); ++p; } }
      while (d && dirkey[d - 1] == '\\') --d;
      dirkey[d] = 0; }
    for (;;) {
        uint8_t *b = msg_begin(0x0e);
        uint32_t off, len, pos;
        s16(b, 33); b[2] = 0x03; b[3] = first ? 1u : 0u;     /* FileBothDirectoryInformation, restart */
        mcopy(b + 8, h.id, 16); s16(b + 24, HDR + 32); s16(b + 26, 2); s32(b + 28, max_io > 32768u ? 32768u : max_io);
        b[32] = '*'; b[33] = 0;
        first = 0;
        if (!transact(34)) return -2;
        if (last_status == ST_NO_MORE_FILES) break;
        if (last_status != ST_OK) { smb_close(&h); return -2; }
        off = l16(rx + HDR + 2); len = l32(rx + HDR + 4);
        if (off + len > rx_len) break;
        for (pos = off; pos + 94u <= off + len; ) {
            const uint8_t *e = rx + pos;
            uint32_t next = l32(e), nlen = l32(e + 60) / 2u, slen16 = e[68] / 2u;
            char name[96], sh[13];
            uint32_t j;
            for (j = 0; j < nlen && j < 95u; ++j) { uint16_t c = l16(e + 94 + 2 * j); name[j] = c < 128u ? (char)c : '_'; }
            name[j] = 0;
            if (!(name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])))) {
                /* 8.3 name for ATOS */
                if (slen16) {
                    for (j = 0; j < slen16 && j < 12u; ++j) sh[j] = upc((char)l16(e + 70 + 2 * j));
                    sh[j] = 0;
                } else if (fits83(name)) {
                    for (j = 0; name[j] && j < 12u; ++j) sh[j] = upc(name[j]);
                    sh[j] = 0;
                }
                else {
                    unsigned b8 = 0, x = 0; const char *dot = 0, *s;
                    for (s = name; *s; ++s) if (*s == '.') dot = s;
                    for (s = name; *s && s != dot && b8 < 6u; ++s) { char c = upc(*s); if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') sh[b8++] = c; }
                    if (!b8) sh[b8++] = 'X';
                    ++mangled;
                    if (mangled > 9u && b8 > 5u) b8 = 5;
                    sh[b8++] = '~';
                    if (mangled > 9u) sh[b8++] = (char)('0' + (mangled / 10u) % 10u);
                    sh[b8++] = (char)('0' + mangled % 10u);
                    if (dot) { sh[b8++] = '.'; for (s = dot + 1; *s && x < 3u; ++s) { char c = upc(*s); if (c > ' ' && c != '.') { sh[b8++] = c; ++x; } } }
                    sh[b8] = 0;
                    { alias_t *a = 0; unsigned m;
                      for (m = 0; m < 48u && !a; ++m) if (aliases[m].longn[0] && seq(aliases[m].dir, dirkey) && seq(aliases[m].longn, name)) a = &aliases[m];
                      if (!a) a = &aliases[alias_next++ % 48u];
                      mcopy(a->dir, dirkey, 64); mcopy(a->shortn, sh, 13);
                      for (j = 0; name[j] && j < 95u; ++j) a->longn[j] = name[j];
                      a->longn[j] = 0; }
                }
                if (total >= q->a1 && put < q->a2 && (put + 1u) * 32u <= q->cap) {
                    uint8_t *o = page + put * 32u;
                    uint32_t sz = l32(e + 40), dt = ft_to_dos(e + 24), at = l32(e + 56);
                    mzero(o, 32);
                    for (j = 0; sh[j] && j < 12u; ++j) o[j] = (uint8_t)sh[j];
                    o[13] = attr_fat(at);
                    if (at & 0x10u) sz = 0;
                    o[16] = (uint8_t)(sz >> 24); o[17] = (uint8_t)(sz >> 16); o[18] = (uint8_t)(sz >> 8); o[19] = (uint8_t)sz;
                    o[20] = (uint8_t)(dt >> 24); o[21] = (uint8_t)(dt >> 16); o[22] = (uint8_t)(dt >> 8); o[23] = (uint8_t)dt;
                    ++put;
                }
                ++total;
            }
            if (!next) break;
            pos += next;
        }
    }
    smb_close(&h);
    q->out0 = total;
    return (int32_t)put;
}

static int has_tilde(const char *p) { for (; *p; ++p) if (*p == '~') return 1; return 0; }
static void relist_parent(const char *path)
{
    static knetfs_req_t lq;
    uint32_t i, cut = 0;
    for (i = 0; path[i] && i < 63u; ++i) { lq.path[i] = path[i]; if (path[i] == '\\' || path[i] == '/') cut = i; }
    lq.path[cut] = 0;
    /* one listing walks the whole directory and fills the alias table */
    lq.op = 2; lq.a1 = 0; lq.a2 = 1; lq.buf = (uint32_t)(uintptr_t)(tx + IOBUF - 600u); lq.cap = 32;
    (void)op_list(&lq);
}
static int32_t netfs_call(knetfs_req_t *q)
{
    int32_t r = -2;
    int tries, relisted = 0;
    if (!q) return -1;
    for (tries = 0; tries < 2; ++tries) {
        if (!connect_share()) { r = -2; continue; }
        switch (q->op) {
        case 1: r = op_stat(q); break;
        case 2: r = op_list(q); break;
        case 3: r = op_read(q, q->a1, (uint8_t *)(uintptr_t)q->buf, q->a2 < q->cap ? q->a2 : q->cap); break;
        case 4: r = op_save(q, 0); break;
        case 5: r = op_write_at(q); break;
        case 6: r = op_mkdir(q); break;
        case 7: case 10: r = op_delete(q); break;
        case 8: r = op_move(q); break;
        case 9: r = op_save(q, 1); break;
        default: return -1;
        }
        if (r == -1 && q->op != 2 && q->op != 6 && !relisted && has_tilde(q->path)) {
            relisted = 1;                      /* NAME~N not known yet: list its directory, try again */
            relist_parent(q->path);
            --tries;
            continue;
        }
        if (connected) break;                  /* transport ok: the answer stands */
    }
    if (r < 0) stats[1]++;
    return r;
}
static int netfs_status(char *text, uint32_t cap)
{
    const char *parts[5];
    uint32_t n = 0, i, k;
    parts[0] = "\\\\"; parts[1] = cfg_server; parts[2] = "\\"; parts[3] = cfg_share;
    parts[4] = connected ? " (connected)" : " (not connected)";
    if (!text || !cap) return 0;
    for (i = 0; i < 5u; ++i) for (k = 0; parts[i][k] && n + 1u < cap; ++k) text[n++] = parts[i][k];
    text[n] = 0;
    return connected;
}

/* --- configuration file ------------------------------------------------------------ */
static void cfg_set(char *dst, const char *v, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n && i < 47u; ++i) dst[i] = v[i];
    dst[i] = 0;
}
static int load_config(void)
{
    static const char name[11] = {'S','M','B',' ',' ',' ',' ',' ','C','F','G'};
    static char text[1024];
    uint32_t size = 0, i = 0;
    cfg_server[0] = cfg_share[0] = cfg_user[0] = cfg_pass[0] = cfg_domain[0] = 0;
    cfg_port = 445;
    if (!kapi->system_file_size || !kapi->load_system_file) return 0;
    if (!kapi->system_file_size(name, &size) || !size || size >= sizeof text) return 0;
    if (!kapi->load_system_file(name, text, sizeof text - 1u, &size)) return 0;
    text[size] = 0;
    while (i < size) {
        uint32_t a = i, eq = 0, e;
        while (i < size && text[i] != '\n' && text[i] != '\r') { if (!eq && text[i] == '=') eq = i; ++i; }
        e = i;
        while (i < size && (text[i] == '\n' || text[i] == '\r')) ++i;
        if (!eq || text[a] == '#' || text[a] == ';') continue;
        {   const char *k = text + a, *v = text + eq + 1; uint32_t kl = eq - a, vl = e - eq - 1;
            while (vl && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) --vl;
            while (kl && (k[kl - 1] == ' ')) --kl;
            if (kl == 6 && k[0] == 'S' && k[1] == 'E') cfg_set(cfg_server, v, vl);
            else if (kl == 5 && k[0] == 'S' && k[1] == 'H') cfg_set(cfg_share, v, vl);
            else if (kl == 4 && k[0] == 'U') cfg_set(cfg_user, v, vl);
            else if (kl == 8 && k[0] == 'P') cfg_set(cfg_pass, v, vl);
            else if (kl == 6 && k[0] == 'D') cfg_set(cfg_domain, v, vl);
            else if (kl == 4 && k[0] == 'P') { uint32_t p = 0, j; for (j = 0; j < vl; ++j) if (v[j] >= '0' && v[j] <= '9') p = p * 10u + (uint32_t)(v[j] - '0'); if (p && p < 65536u) cfg_port = (uint16_t)p; }
        }
    }
    return cfg_server[0] && cfg_share[0];
}

static int netfs_reload(void)
{
    drop();
    mzero(aliases, sizeof aliases);
    return load_config();
}

int smb_module_main(const kernel_module_api_t *api)
{
    if (!api || api->magic != KERNEL_MODULE_API_MAGIC || !api->register_service || !api->find_service || !api->alloc)
        return 0;
    kapi = api;
    timer = (const kernel_timer_service_t *)api->find_service(KERNEL_SERVICE_TIMER, KERNEL_TIMER_VERSION);
    net = (const kernel_net_service_t *)api->find_service(KERNEL_SERVICE_NET, KERNEL_NET_VERSION);
    if (!timer || !timer->ticks || !net || net->magic != KERNEL_NET_MAGIC) return 0;
    if (timer->frequency_hz) hz = timer->frequency_hz;
    if (!load_config()) return 0;
    tx = (uint8_t *)api->alloc(IOBUF + 8u, 16u, 0x010cu, 3u, 1);
    rx = (uint8_t *)api->alloc(IOBUF + 8u, 16u, 0x010cu, 3u, 1);
    if (!tx || !rx) return 0;
    svc.magic = KERNEL_NETFS_MAGIC;
    svc.version = KERNEL_NETFS_VERSION;
    svc.size = (uint16_t)sizeof(svc);
    svc.call = netfs_call;
    svc.status = netfs_status;
    svc.stats = stats;
    svc.reload = netfs_reload;
    return api->register_service(KERNEL_SERVICE_NETFS, KERNEL_NETFS_VERSION, &svc);
}
