/* web_tls.h - HTTPS for WebATOS: TLS 1.0-1.2 with BearSSL (31.12.2026, stage D).
 *
 * One connection at a time (the browser's loader).  The caller owns the TCP
 * connection and passes two functions that move bytes; wtls_pump() moves
 * records between them and the BearSSL engine without blocking (except the
 * handshake arithmetic: a few seconds on a 68030 for the first connection to
 * a server; later connections to it resume the session and skip that).
 * Certificates are checked against \SYSTEM\WEB\CACERTS.BIN
 * (tools/mk_web_cacerts.py) and the clock; without a clock only the chain
 * and the name are checked (wtls_time_unknown).
 */
#ifndef WEB_TLS_H
#define WEB_TLS_H
#include <stdint.h>

/* trust anchors: the blob must stay in memory; mem holds the index (>= 16 KB) */
int wtls_anchors(const uint8_t *blob, uint32_t len, void *mem, uint32_t bytes);   /* count, or < 0 */
/* the clock: days since 1 Jan 0 AD (Gregorian) and seconds in the day; 0 = unknown */
void wtls_time(uint32_t days, uint32_t seconds);
uint32_t wtls_days(int year, int month, int day);
/* start a connection to host (SNI and certificate name); seed: entropy */
void wtls_set_cpu(int cpu);
int wtls_cpu(void);                         /* diagnostics: cpu given, +100 when 31-bit code is used */                /* ATOS SYSTEM_REPORT cpu: 3 = 030, 4 = 040, 5 = 060 */
int wtls_start(const char *host, const void *seed, uint32_t seed_len);
typedef int32_t (*wtls_io)(void *buf, uint32_t len);      /* bytes moved, 0 none now, < 0 closed/error */
/* move data: out/out_len = application data to send (the HTTP request),
   *out_done counts what went; in() receives decrypted bytes.
   Returns 1 progress, 0 nothing to do now, 2 closed cleanly, < 0 error */
int wtls_pump(wtls_io net_send, wtls_io net_recv, const uint8_t *out, uint32_t out_len, uint32_t *out_done,
              void (*in)(const uint8_t *d, uint32_t n), int peer_closed);
int wtls_handshake_done(void);
int wtls_resumed(void);
int wtls_verified(void);                    /* handshake done and the server's chain checked (or resumed) */
int wtls_error(void);                      /* BearSSL error code of the last failure */
const char *wtls_error_text(int err);      /* Polish, for the error page */
const char *wtls_cipher(void);
void wtls_debug(uint32_t out[4]);
void wtls_clock(uint32_t (*f)(void));        /* timer for wtls_profile */
void wtls_profile(uint32_t out[16]);       /* EC mul/mulgen/muladd, ECDSA, RSA: count and time; curves; RSA bits; P-384 muladd; chain check; handshake end */
#endif
