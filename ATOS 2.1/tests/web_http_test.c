#include <stdio.h>
#include <string.h>
#include "web.h"
#include "web_http.h"
static int fails;
static void R(const char *b, const char *r, const char *want)
{ char o[1024]; wurl_resolve(b, r, o, sizeof o); if (strcmp(o, want)) { printf("FAIL %s + %s = %s (want %s)\n", b, r, o, want); fails++; } }
int main(void)
{
    static whttp_t h; static uint8_t body[100000]; wurl_t u; char o[2048];
    R("http://a.com/b/c/d.html", "e.html", "http://a.com/b/c/e.html");
    R("http://a.com/b/c/d.html", "../e.html", "http://a.com/b/e.html");
    R("http://a.com/b/c/d.html", "../../../e.html", "http://a.com/e.html");
    R("http://a.com/b/c/d.html", "/x?y=1#z", "http://a.com/x?y=1");
    R("http://a.com/b/c/d.html?q=1", "?q=2", "http://a.com/b/c/d.html?q=2");
    R("https://a.com/b/", "//cdn.b.com/x.js", "https://cdn.b.com/x.js");
    R("http://a.com:8080/b/", "./c/./d", "http://a.com:8080/b/c/d");
    R("http://a.com/b/", "HTTPS://X.org/Y", "HTTPS://X.org/Y");
    R("http://a.com", "x", "http://a.com/x");
    R("http://a.com/b/c", "#top", "http://a.com/b/c");
    if (!wurl_parse(&u, "example.com") || strcmp(u.host, "example.com") || strcmp(u.path, "/") || u.port != 80) { puts("FAIL parse"); fails++; }
    if (!wurl_parse(&u, "https://Ex.com:8443/a b?c=ą") || u.port != 8443 || strcmp(u.path, "/a%20b?c=%C4%85")) { printf("FAIL parse2 %s\n", u.path); fails++; }
    whttp_request(o, sizeof o, &u, 1); if (!strstr(o, "GET https://ex.com:8443/a%20b")) { puts("FAIL req"); fails++; }
    /* chunked, split at every byte */
    {   const char *r = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=ISO-8859-2\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nHello\r\n7;ext=1\r\n, World\r\n0\r\nX: y\r\n\r\n";
        size_t i; whttp_init(&h, body, sizeof body);
        for (i = 0; i < strlen(r); ++i) whttp_feed(&h, (const uint8_t *)r + i, 1);
        if (h.state != 2 || h.body_len != 12 || memcmp(body, "Hello, World", 12) || strcmp(h.content_type, "text/html") || strcmp(h.charset, "ISO-8859-2"))
        { printf("FAIL chunked st %d len %u ct '%s' cs '%s'\n", h.state, h.body_len, h.content_type, h.charset); fails++; } }
    {   const char *r = "HTTP/1.0 301 Moved\r\nLocation: https://x.y/\r\nContent-Length: 3\r\n\r\nabcEXTRA";
        whttp_init(&h, body, sizeof body); whttp_feed(&h, (const uint8_t *)r, strlen(r));
        if (h.state != 2 || h.status != 301 || strcmp(h.location, "https://x.y/") || h.body_len != 3) { puts("FAIL 301"); fails++; } }
    {   const char *r = "HTTP/1.1 200 OK\nContent-Type: text/plain\n\nno length body";
        whttp_init(&h, body, 5); whttp_feed(&h, (const uint8_t *)r, strlen(r)); whttp_eof(&h);
        if (h.state != 2 || h.body_len != 5 || !h.overflow) { printf("FAIL eof %d %u\n", h.state, h.body_len); fails++; } }
    printf("%s (%d)\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}
