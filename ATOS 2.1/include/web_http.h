/* web_http.h - URLs and HTTP/1.1 for WEB.APP (31.12.2026). */
#ifndef WEB_HTTP_H
#define WEB_HTTP_H
#include <stdint.h>

#define URL_MAX 1024u
typedef struct {
    uint8_t https;
    uint16_t port;
    char host[128];
    char path[URL_MAX];          /* "/..." with the query, without #fragment */
} wurl_t;
/* parse an absolute URL ("example.com" alone counts as http://example.com/) */
int wurl_parse(wurl_t *u, const char *text);
/* resolve ref against base (both UTF-8) into out (absolute, cap bytes) */
void wurl_resolve(const char *base, const char *ref, char *out, uint32_t cap);
void wurl_format(const wurl_t *u, char *out, uint32_t cap);

/* request: absolute form when going through a proxy */
uint32_t whttp_request(char *out, uint32_t cap, const wurl_t *u, int via_proxy);
/* one more header line ("Name: value\r\n") in every request, or 0 */
void whttp_set_extra(const char *line);

/* response parser: feed bytes as they come */
typedef struct {
    uint8_t state;               /* 0 headers, 1 body, 2 done, 3 error */
    uint8_t chunked, has_len;
    uint16_t status;
    uint32_t content_len;
    uint32_t chunk_left;         /* chunked: bytes left in this chunk */
    uint8_t chunk_state;         /* 0 size line, 1 data, 2 CRLF after data, 3 trailer */
    char chunk_line[20]; uint8_t chunk_ll;
    char hdr[4096]; uint32_t hdr_len; uint8_t skip;   /* skip: dropping a long unwanted header line */
    char content_type[64];
    char charset[24];
    char location[URL_MAX];
    char final_url[URL_MAX];     /* X-ATOS-URL from the proxy */
    char date[40];               /* Date: (the clock for certificates on an Atari without one) */
    uint8_t *body; uint32_t body_len, body_cap;
    uint8_t overflow;            /* body bigger than body_cap: the rest is dropped */
    uint32_t got;                /* body bytes received (also the dropped ones) */
    uint8_t gzip;
} whttp_t;
void whttp_init(whttp_t *h, uint8_t *body, uint32_t cap);
void whttp_feed(whttp_t *h, const uint8_t *d, uint32_t n);
/* connection closed by the server: finish (body without length ends here) */
void whttp_eof(whttp_t *h);
#endif
