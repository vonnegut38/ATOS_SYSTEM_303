/* web_tls.c - HTTPS for WebATOS with BearSSL (31.12.2026, stage D).  See web_tls.h. */
#include "bearssl.h"
#include "web.h"
#include "web_tls.h"
#include "web_ecv.h"

static br_ssl_client_context sc;
static br_x509_minimal_context xc;
static unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
static br_x509_trust_anchor *tas;
static uint32_t ntas;
static uint32_t now_days, now_secs;
static int last_err, hs_done, resumed, verified;
static int fast64;                         /* CPU has 32x32->64 MULU.L (68020-68040) */
static int cpu_seen = -1;
void wtls_set_cpu(int cpu) { cpu_seen = cpu; fast64 = cpu >= 2 && cpu <= 4; }
int wtls_cpu(void) { return fast64 ? 100 + cpu_seen : cpu_seen; }
static uint32_t dbg_calls, dbg_in, dbg_out, dbg_state;

/* --- timing of the expensive operations (shown on the error page) -------------------- */
static uint32_t (*clk)(void);
void wtls_clock(uint32_t (*f)(void)) { clk = f; }
static uint32_t prof[16];   /* 0/1 ec mul n/t, 2/3 mulgen, 4/5 muladd, 6/7 ecdsa n/t, 8/9 rsa n/t, 10 curves, 11 rsa bits, 12/13 P-384 muladd, 14 chain check time, 15 handshake end */
static const br_ec_impl *ec_real;
static br_ec_impl ec_wrap;
static uint32_t T(void) { return clk ? clk() : 0; }
static uint32_t t_start;
static uint32_t w_mul(unsigned char *G, size_t Glen, const unsigned char *x, size_t xlen, int curve)
{ uint32_t t = T(), r = ec_real->mul(G, Glen, x, xlen, curve); prof[0]++; prof[1] += T() - t; prof[10] |= 1u << (curve & 31); return r; }
static size_t w_mulgen(unsigned char *R, const unsigned char *x, size_t xlen, int curve)
{ uint32_t t = T(); size_t r = ec_real->mulgen(R, x, xlen, curve); prof[2]++; prof[3] += T() - t; prof[10] |= 1u << (curve & 31); return r; }
static uint32_t w_muladd(unsigned char *A, const unsigned char *B, size_t len, const unsigned char *x, size_t xlen,
                         const unsigned char *y, size_t ylen, int curve)
{ uint32_t t = T(), r = ec_real->muladd(A, B, len, x, xlen, y, ylen, curve); t = T() - t; prof[4]++; prof[5] += t;
  if (curve == BR_EC_secp384r1) { prof[12]++; prof[13] += t; } prof[10] |= 1u << (curve & 31); return r; }
static br_ecdsa_vrfy ecdsa_real;
/* signatures already checked (SHA-256 of what was checked): the same CA
   certificates come on every visit and in a retry - their P-384/RSA signatures
   are not computed again.  Only good results are kept. */
#define SIGC 48u
static struct { uint8_t key[32]; uint8_t out[64]; uint8_t outlen, used; } sigc[SIGC];
static unsigned sigc_next;
static void sig_key(uint8_t key[32], const void *a, size_t al, const void *b, size_t bl, const void *c, size_t cl, const void *d, size_t dl)
{
    br_sha256_context h; br_sha256_init(&h);
    br_sha256_update(&h, a, al); br_sha256_update(&h, b, bl); br_sha256_update(&h, c, cl); br_sha256_update(&h, d, dl);
    br_sha256_out(&h, key);
}
static int sigc_find(const uint8_t key[32]) { unsigned i; for (i = 0; i < SIGC; ++i) if (sigc[i].used && !memcmp(sigc[i].key, key, 32)) return (int)i; return -1; }
static void sigc_put(const uint8_t key[32], const void *out, size_t outlen)
{
    unsigned i = sigc_next++ % SIGC;
    web_memcpy(sigc[i].key, key, 32); sigc[i].outlen = (uint8_t)(outlen > 64u ? 64u : outlen);
    if (out && outlen) web_memcpy(sigc[i].out, out, sigc[i].outlen);
    sigc[i].used = 1;
}
static uint32_t w_ecdsa(const br_ec_impl *impl, const void *hash, size_t hash_len, const br_ec_public_key *pk, const void *sig, size_t sig_len)
{
    uint8_t key[32]; uint32_t t, r; uint8_t cv = (uint8_t)pk->curve;
    sig_key(key, &cv, 1, hash, hash_len, pk->q, pk->qlen, sig, sig_len);
    if (sigc_find(key) >= 0) return 1;
    t = T(); r = ecdsa_real(impl, hash, hash_len, pk, sig, sig_len); prof[6]++; prof[7] += T() - t; prof[10] |= 1u << (pk->curve & 31);
    if (r == 1) sigc_put(key, 0, 0);
    return r;
}
static br_rsa_pkcs1_vrfy rsa_real;
static uint32_t w_rsa(const unsigned char *x, size_t xlen, const unsigned char *oid, size_t hl, const br_rsa_public_key *pk, unsigned char *out)
{
    uint8_t key[32]; uint32_t t, r; int k; uint8_t hb = (uint8_t)hl;
    sig_key(key, x, xlen, oid ? oid : (const unsigned char *)"", oid ? (size_t)oid[0] + 1u : 0u, pk->n, pk->nlen, pk->e, pk->elen);
    key[0] ^= hb;
    if ((k = sigc_find(key)) >= 0 && sigc[k].outlen == hl) { web_memcpy(out, sigc[k].out, (uint32_t)hl); return 1; }
    t = T(); r = rsa_real(x, xlen, oid, hl, pk, out); prof[8]++; prof[9] += T() - t; if (pk->nlen * 8u > prof[11]) prof[11] = (uint32_t)pk->nlen * 8u;
    if (r == 1) sigc_put(key, out, hl);
    return r;
}
void wtls_profile(uint32_t out[16]) { unsigned i; for (i = 0; i < 16u; ++i) out[i] = prof[i]; }

/* --- certificate chain checked after the handshake --------------------------------------
   Checking a chain takes several seconds on a 68030 (a P-384 signature ~4 s) and
   servers give up a handshake after ~15-20 s.  During the handshake only the
   server's own key is taken from its certificate (needed for the key exchange
   signature); the whole chain is checked with br_x509_minimal as soon as the
   handshake is done and before anything is sent or shown (wtls_pump); the
   session is remembered only after that. */
#define DX_BUF 24576u
#define DX_CERTS 10u
static struct {
    const br_x509_class *vtable;
    br_x509_decoder_context dc;
    uint8_t buf[DX_BUF]; uint32_t len, start[DX_CERTS + 1], n; int over, pending;
    char name[64];
} dx;
static void dx_start_chain(const br_x509_class **ctx, const char *server_name)
{
    unsigned k;
    (void)ctx; dx.len = 0; dx.n = 0; dx.over = 0; dx.pending = 0;
    for (k = 0; k < 63u && server_name && server_name[k]; ++k) dx.name[k] = server_name[k];
    dx.name[k] = 0;
    br_x509_decoder_init(&dx.dc, 0, 0);
}
static void dx_start_cert(const br_x509_class **ctx, uint32_t length)
{
    (void)ctx; (void)length;
    if (dx.n < DX_CERTS) dx.start[dx.n] = dx.len; else dx.over = 1;
}
static void dx_append(const br_x509_class **ctx, const unsigned char *b, size_t len)
{
    (void)ctx;
    if (dx.n == 0) br_x509_decoder_push(&dx.dc, b, len);          /* the server's certificate */
    if (dx.over || dx.n >= DX_CERTS || dx.len + len > DX_BUF) { dx.over = 1; return; }
    web_memcpy(dx.buf + dx.len, b, (uint32_t)len); dx.len += (uint32_t)len;
}
static void dx_end_cert(const br_x509_class **ctx) { (void)ctx; if (dx.n < DX_CERTS) { dx.n++; dx.start[dx.n] = dx.len; } }
static unsigned dx_end_chain(const br_x509_class **ctx)
{
    (void)ctx;
    if (!dx.n) return BR_ERR_X509_EMPTY_CHAIN;
    if (dx.over) return BR_ERR_X509_LIMIT_EXCEEDED;
    if (br_x509_decoder_last_error(&dx.dc)) return (unsigned)br_x509_decoder_last_error(&dx.dc);
    if (!br_x509_decoder_get_pkey(&dx.dc)) return BR_ERR_X509_INVALID_VALUE;
    dx.pending = 1;
    return 0;
}
static const br_x509_pkey *dx_get_pkey(const br_x509_class *const *ctx, unsigned *usages)
{
    (void)ctx;
    if (usages) *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return br_x509_decoder_get_pkey(&dx.dc);
}
static const br_x509_class dx_vtable = {
    sizeof dx, dx_start_chain, dx_start_cert, dx_append, dx_end_cert, dx_end_chain, dx_get_pkey
};
/* the real check: BearSSL's x509_minimal over the saved chain; 0 = good */
static int dx_verify(void)
{
    const br_x509_class **v = &xc.vtable;
    const br_x509_pkey *real, *seen;
    unsigned i, r;
    (*v)->start_chain(v, dx.name);
    for (i = 0; i < dx.n; ++i) {
        (*v)->start_cert(v, dx.start[i + 1] - dx.start[i]);
        (*v)->append(v, dx.buf + dx.start[i], dx.start[i + 1] - dx.start[i]);
        (*v)->end_cert(v);
    }
    r = (*v)->end_chain(v);
    if (r) return (int)r;
    /* the key the handshake used must be the key of the checked chain */
    {   unsigned use = 0, need = sc.eng.session.cipher_suite >= 0xC000u ? BR_KEYTYPE_SIGN : BR_KEYTYPE_KEYX;
        real = (*v)->get_pkey(v, &use); seen = br_x509_decoder_get_pkey(&dx.dc);
        if (real && !(use & need)) return BR_ERR_WRONG_KEY_USAGE; }
    if (!real || !seen || real->key_type != seen->key_type) return BR_ERR_X509_BAD_SIGNATURE;
    if (real->key_type == BR_KEYTYPE_RSA) {
        if (real->key.rsa.nlen != seen->key.rsa.nlen || real->key.rsa.elen != seen->key.rsa.elen ||
            memcmp(real->key.rsa.n, seen->key.rsa.n, real->key.rsa.nlen) || memcmp(real->key.rsa.e, seen->key.rsa.e, real->key.rsa.elen))
            return BR_ERR_X509_BAD_SIGNATURE;
    } else if (real->key.ec.curve != seen->key.ec.curve || real->key.ec.qlen != seen->key.ec.qlen ||
               memcmp(real->key.ec.q, seen->key.ec.q, real->key.ec.qlen)) return BR_ERR_X509_BAD_SIGNATURE;
    return 0;
}

/* a few servers' sessions: a later connection skips the slow key exchange */
#define SESS 8u
static struct { char host[64]; br_ssl_session_parameters p; uint8_t used; } sess[SESS];
static unsigned sess_next;
static char cur_host[64];

static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
int wtls_anchors(const uint8_t *b, uint32_t n, void *mem, uint32_t bytes)
{
    uint32_t p = 6, count, i;
    if (n < 6u || b[0] != 'W' || b[1] != 'T' || b[2] != 'A' || b[3] != '1') return -1;
    count = be16(b + 4);
    if (count * sizeof(br_x509_trust_anchor) > bytes) count = bytes / sizeof(br_x509_trust_anchor);
    tas = (br_x509_trust_anchor *)mem;
    for (i = 0; i < count && p + 4u <= n; ++i) {
        br_x509_trust_anchor *t = &tas[i];
        uint32_t kt = b[p], dl = be16(b + p + 2);
        p += 4;
        t->dn.data = (unsigned char *)(uintptr_t)(b + p); t->dn.len = dl; p += dl;
        t->flags = BR_X509_TA_CA;
        if (kt == 1u) {
            uint32_t nl = be16(b + p), el;
            t->pkey.key_type = BR_KEYTYPE_RSA;
            t->pkey.key.rsa.n = (unsigned char *)(uintptr_t)(b + p + 2); t->pkey.key.rsa.nlen = nl; p += 2u + nl;
            el = be16(b + p);
            t->pkey.key.rsa.e = (unsigned char *)(uintptr_t)(b + p + 2); t->pkey.key.rsa.elen = el; p += 2u + el;
        } else {
            uint32_t ql;
            t->pkey.key_type = BR_KEYTYPE_EC;
            t->pkey.key.ec.curve = b[p];
            ql = be16(b + p + 1);
            t->pkey.key.ec.q = (unsigned char *)(uintptr_t)(b + p + 3); t->pkey.key.ec.qlen = ql; p += 3u + ql;
        }
        if (p > n) break;
    }
    ntas = i;
    return (int)ntas;
}
void wtls_time(uint32_t days, uint32_t seconds) { now_days = days; now_secs = seconds; }
uint32_t wtls_days(int y, int m, int d)
{
    /* days since 1970-01-01 (H. Hinnant's days_from_civil), + 719528 */
    int32_t era, yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (uint32_t)(era * 146097 + doe - 719468 + 719528);
}
/* no clock: accept the validity period, check everything else */
static int any_time(void *ctx, uint32_t nbd, uint32_t nbs, uint32_t nad, uint32_t nas)
{ (void)ctx; (void)nbd; (void)nbs; (void)nad; (void)nas; return 0; }

int wtls_start(const char *host, const void *seed, uint32_t seed_len)
{
    unsigned i, k;
    int resume = 0;
    last_err = 0; hs_done = 0; resumed = 0; verified = 0; dbg_calls = dbg_in = dbg_out = dbg_state = 0;
    static const uint16_t suites[] = {
        /* ChaCha20 first: much cheaper than AES-GCM on a 68030 without tables in cache */
        BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256, BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA256, BR_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA, BR_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA,
        BR_TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA,
        BR_TLS_RSA_WITH_AES_128_GCM_SHA256, BR_TLS_RSA_WITH_AES_256_GCM_SHA384,
        BR_TLS_RSA_WITH_AES_128_CBC_SHA256, BR_TLS_RSA_WITH_AES_128_CBC_SHA, BR_TLS_RSA_WITH_AES_256_CBC_SHA,
        BR_TLS_RSA_WITH_3DES_EDE_CBC_SHA
    };
    br_ssl_client_init_full(&sc, &xc, tas, ntas);
    br_ssl_engine_set_suites(&sc.eng, suites, sizeof suites / sizeof suites[0]);
    /* 68k: the "15-bit" big-integer and curve code multiplies 16x16->32
       (MULU.W); the 31/64-bit versions need 32x32->64, which the 68060 does
       not have (and the 68030 does slowly) */
    {   const br_ec_impl *ec; br_ecdsa_vrfy ev; br_rsa_pkcs1_vrfy rv;
        if (fast64) {   /* 68030/68040: hardware 32x32->64 multiply, 31-bit arithmetic (files built -m68030) */
            ec = &br_ec_all_m31; ev = &br_ecdsa_i31_vrfy_asn1; rv = &br_rsa_i31_pkcs1_vrfy;
            br_ssl_client_set_rsapub(&sc, &br_rsa_i31_public);
        } else {        /* 68060 has no 64-bit MULU.L: 15-bit arithmetic */
            ec = &br_ec_all_m15; ev = &br_ecdsa_i15_vrfy_asn1; rv = &br_rsa_i15_pkcs1_vrfy;
            br_ssl_client_set_rsapub(&sc, &br_rsa_i15_public);
        }
        ec = fast64 ? wecv_impl(ec) : wecv_impl60(ec);  /* signatures: fast variable-time check (web_ecv.c) */
        ec_real = ec; ec_wrap = *ec; ec_wrap.mul = w_mul; ec_wrap.mulgen = w_mulgen; ec_wrap.muladd = w_muladd;
        ecdsa_real = ev; rsa_real = rv;
        { unsigned j; for (j = 0; j < 16u; ++j) prof[j] = 0; }
        t_start = T();
        br_ssl_engine_set_ec(&sc.eng, &ec_wrap);
        br_ssl_engine_set_rsavrfy(&sc.eng, w_rsa);
        br_ssl_engine_set_ecdsa(&sc.eng, w_ecdsa);
        br_x509_minimal_set_rsa(&xc, w_rsa);
        br_x509_minimal_set_ecdsa(&xc, &ec_wrap, w_ecdsa);
    }
    br_ssl_engine_set_ghash(&sc.eng, &br_ghash_ctmul32);
    br_ssl_engine_set_poly1305(&sc.eng, &br_poly1305_ctmul32_run);
    if (now_days) br_x509_minimal_set_time(&xc, now_days, now_secs);
    else br_x509_minimal_set_time_callback(&xc, 0, any_time);
    br_ssl_engine_set_x509(&sc.eng, &dx.vtable);   /* chain checked after the handshake */
    dx.vtable = &dx_vtable; dx.pending = 0;
    br_ssl_engine_set_buffer(&sc.eng, iobuf, sizeof iobuf, 1);
    br_ssl_engine_inject_entropy(&sc.eng, seed, seed_len);
    for (k = 0; k < 63u && host[k]; ++k) cur_host[k] = host[k];
    cur_host[k] = 0;
    for (i = 0; i < SESS; ++i) if (sess[i].used && web_strieq(sess[i].host, cur_host)) {
        br_ssl_engine_set_session_parameters(&sc.eng, &sess[i].p); resume = 1; break; }
    if (!br_ssl_client_reset(&sc, host, resume)) { last_err = br_ssl_engine_last_error(&sc.eng); return -1; }
    return 0;
}
static void remember_session(void)
{
    unsigned i;
    for (i = 0; i < SESS; ++i) if (sess[i].used && web_strieq(sess[i].host, cur_host)) break;
    if (i == SESS) { i = sess_next++ % SESS; }
    web_strcpy(sess[i].host, cur_host, sizeof sess[i].host);
    br_ssl_engine_get_session_parameters(&sc.eng, &sess[i].p);
    sess[i].used = 1;
}
static void forget_session(void)
{ unsigned i; for (i = 0; i < SESS; ++i) if (sess[i].used && web_strieq(sess[i].host, cur_host)) sess[i].used = 0; }

int wtls_pump(wtls_io net_send, wtls_io net_recv, const uint8_t *out, uint32_t out_len, uint32_t *out_done,
              void (*in)(const uint8_t *d, uint32_t n), int peer_closed)
{
    br_ssl_engine_context *e = &sc.eng;
    unsigned st = br_ssl_engine_current_state(e);
    int progress = 0;
    ++dbg_calls; dbg_state = st;
    if (st & BR_SSL_CLOSED) {
        last_err = br_ssl_engine_last_error(e);
        if (last_err && last_err != BR_ERR_OK) { if (!hs_done) forget_session(); return -1; }
        return 2;
    }
    if (!hs_done && (st & (BR_SSL_SENDAPP | BR_SSL_RECVAPP))) {
        br_ssl_session_parameters p;
        hs_done = 1;
        br_ssl_engine_get_session_parameters(e, &p);
        resumed = 0;
        {   unsigned i;
            for (i = 0; i < SESS; ++i)
                if (sess[i].used && web_strieq(sess[i].host, cur_host) && sess[i].p.session_id_len == p.session_id_len &&
                    p.session_id_len && !memcmp(sess[i].p.session_id, p.session_id, p.session_id_len)) resumed = 1;
        }
        prof[15] = T() - t_start;
        if (dx.pending && !resumed) {         /* a full handshake: now the chain */
            int r; uint32_t t0;
            /* the server gets "GET " first: a started request keeps it waiting
               while the chain is checked, and these 4 bytes tell nothing */
            if ((st & BR_SSL_SENDAPP) && *out_done == 0 && out_len > 4u && !memcmp(out, "GET ", 4)) {
                size_t len; unsigned char *b = br_ssl_engine_sendapp_buf(e, &len);
                if (len >= 4u) {
                    web_memcpy(b, out, 4); br_ssl_engine_sendapp_ack(e, 4); *out_done = 4;
                    br_ssl_engine_flush(e, 0);
                    if (br_ssl_engine_current_state(e) & BR_SSL_SENDREC) {
                        unsigned char *rb = br_ssl_engine_sendrec_buf(e, &len);
                        int32_t n = net_send(rb, (uint32_t)len);
                        if (n > 0) { br_ssl_engine_sendrec_ack(e, (size_t)n); dbg_out += (uint32_t)n; }
                    }
                }
            }
            t0 = T(); r = dx_verify(); prof[14] = T() - t0;
            dx.pending = 0; progress = 1;
            if (r) { last_err = r; forget_session(); br_ssl_engine_close(e); return -1; }
            verified = 1;
        }
        remember_session();
    }
    if (st & BR_SSL_SENDREC) {
        size_t len; unsigned char *b = br_ssl_engine_sendrec_buf(e, &len);
        int32_t n = net_send(b, (uint32_t)len);
        if (n < 0) { last_err = -1; return -1; }
        if (n > 0) { br_ssl_engine_sendrec_ack(e, (size_t)n); progress = 1; dbg_out += (uint32_t)n; }
    }
    if (st & BR_SSL_RECVAPP) {
        size_t len; unsigned char *b = br_ssl_engine_recvapp_buf(e, &len);
        in(b, (uint32_t)len);
        br_ssl_engine_recvapp_ack(e, len);
        progress = 1;
    }
    if ((st & BR_SSL_SENDAPP) && *out_done < out_len) {
        size_t len; unsigned char *b = br_ssl_engine_sendapp_buf(e, &len);
        uint32_t k = out_len - *out_done;
        if (k > len) k = (uint32_t)len;
        web_memcpy(b, out + *out_done, k);
        br_ssl_engine_sendapp_ack(e, k);
        *out_done += k;
        if (*out_done >= out_len) br_ssl_engine_flush(e, 0);
        progress = 1;
    }
    if (st & BR_SSL_RECVREC) {
        size_t len; unsigned char *b = br_ssl_engine_recvrec_buf(e, &len);
        int32_t n = net_recv(b, (uint32_t)len);
        if (n > 0) { br_ssl_engine_recvrec_ack(e, (size_t)n); progress = 1; dbg_in += (uint32_t)n; }
        else if (n < 0 || peer_closed) {
            /* the server closed TCP without close_notify (common with
               "Connection: close"): for HTTP that is the end of the body */
            br_ssl_engine_close(e);
            if (!hs_done) { last_err = -2; return -1; }
            return 2;
        }
    }
    return progress;
}
int wtls_handshake_done(void) { return hs_done; }
int wtls_resumed(void) { return resumed; }
int wtls_verified(void) { return hs_done && (verified || resumed); }
int wtls_error(void) { return last_err; }
const char *wtls_cipher(void)
{
    switch (sc.eng.session.cipher_suite) {
    case BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256: case BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256: return "ECDHE + ChaCha20";
    case BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256: case BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256: return "ECDHE + AES-128-GCM";
    case BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384: case BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384: return "ECDHE + AES-256-GCM";
    default: return "TLS";
    }
}
const char *wtls_error_text(int err)
{
    if (err == -2) return "Serwer zamkn\xc4\x85\xc5\x82 po\xc5\x82\xc4\x85" "czenie w trakcie uzgadniania szyfrowania (zbyt d\xc5\x82ugie obliczenia albo serwer odrzuci\xc5\x82 Atari).";
    if (err == -1) return "Po\xc5\x82\xc4\x85" "czenie zerwane w trakcie szyfrowania.";
    if (err >= BR_ERR_X509_OK && err < 100) {
        switch (err) {
        case BR_ERR_X509_NOT_TRUSTED: return "Certyfikat serwera nie pochodzi od zaufanego urz\xc4\x99" "du (CACERTS.BIN).";
        case BR_ERR_X509_BAD_SERVER_NAME: return "Certyfikat jest wystawiony na inn\xc4\x85 nazw\xc4\x99 serwera.";
        case BR_ERR_X509_EXPIRED: return "Certyfikat serwera wygas\xc5\x82 albo jeszcze nie obowi\xc4\x85zuje (sprawd\xc5\xba zegar Atari).";
        case BR_ERR_X509_UNSUPPORTED: case BR_ERR_X509_WEAK_PUBLIC_KEY: return "Certyfikat u\xc5\xbcywa nieobs\xc5\x82ugiwanego klucza.";
        default: return "Certyfikat serwera nie przeszed\xc5\x82 sprawdzenia.";
        }
    }
    switch (err) {
    case BR_ERR_UNSUPPORTED_VERSION: return "Serwer wymaga TLS 1.3 albo starszego SSL - BearSSL zna TLS 1.0-1.2.";
    case BR_ERR_BAD_PARAM: case BR_ERR_BAD_HANDSHAKE: return "Serwer odrzuci\xc5\x82 nawi\xc4\x85zanie po\xc5\x82\xc4\x85" "czenia (brak wsp\xc3\xb3lnego szyfru?).";
    default: break;
    }
    if (err == 256 + 70) return "Serwer przyjmuje tylko TLS 1.3 - BearSSL zna TLS do 1.2 (u\xc5\xbcyj proxy).";
    if (err >= 256 && err < 768) return "Serwer przerwa\xc5\x82 po\xc5\x82\xc4\x85" "czenie (alert TLS).";
    return "B\xc5\x82\xc4\x85" "d TLS.";
}

/* numbers for the error page: pump calls, engine state, bytes in/out */
void wtls_debug(uint32_t out[4]) { out[0] = dbg_calls; out[1] = dbg_state; out[2] = dbg_in; out[3] = dbg_out; }
