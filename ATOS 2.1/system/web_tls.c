/* web_tls.c - HTTPS for WebATOS with BearSSL (31.12.2026, stage D).  See web_tls.h. */
#include "bearssl.h"
#include "web.h"
#include "web_tls.h"

static br_ssl_client_context sc;
static br_x509_minimal_context xc;
static unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
static br_x509_trust_anchor *tas;
static uint32_t ntas;
static uint32_t now_days, now_secs;
static int last_err, hs_done, resumed;
static int fast64;                         /* CPU has 32x32->64 MULU.L (68020-68040) */
void wtls_set_cpu(int cpu) { fast64 = cpu >= 2 && cpu <= 4; }
static uint32_t dbg_calls, dbg_in, dbg_out, dbg_state;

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
    last_err = 0; hs_done = 0; resumed = 0; dbg_calls = dbg_in = dbg_out = dbg_state = 0;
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
    if (fast64) {   /* 68030/68040: hardware 32x32->64 multiply, 31-bit arithmetic (files built -m68030) */
        br_ssl_engine_set_ec(&sc.eng, &br_ec_all_m31);
        br_ssl_client_set_rsapub(&sc, &br_rsa_i31_public);
        br_ssl_engine_set_rsavrfy(&sc.eng, &br_rsa_i31_pkcs1_vrfy);
        br_ssl_engine_set_ecdsa(&sc.eng, &br_ecdsa_i31_vrfy_asn1);
        br_x509_minimal_set_rsa(&xc, &br_rsa_i31_pkcs1_vrfy);
        br_x509_minimal_set_ecdsa(&xc, &br_ec_all_m31, &br_ecdsa_i31_vrfy_asn1);
    } else {        /* 68060 has no 64-bit MULU.L: 15-bit arithmetic */
        br_ssl_engine_set_ec(&sc.eng, &br_ec_all_m15);
        br_ssl_client_set_rsapub(&sc, &br_rsa_i15_public);
        br_ssl_engine_set_rsavrfy(&sc.eng, &br_rsa_i15_pkcs1_vrfy);
        br_ssl_engine_set_ecdsa(&sc.eng, &br_ecdsa_i15_vrfy_asn1);
        br_x509_minimal_set_rsa(&xc, &br_rsa_i15_pkcs1_vrfy);
        br_x509_minimal_set_ecdsa(&xc, &br_ec_all_m15, &br_ecdsa_i15_vrfy_asn1);
    }
    br_ssl_engine_set_ghash(&sc.eng, &br_ghash_ctmul32);
    br_ssl_engine_set_poly1305(&sc.eng, &br_poly1305_ctmul32_run);
    if (now_days) br_x509_minimal_set_time(&xc, now_days, now_secs);
    else br_x509_minimal_set_time_callback(&xc, 0, any_time);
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
