/* tests/web_tls_host.c - WebATOS TLS (web_tls.c + BearSSL) against a local server */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include "web.h"
#include "web_tls.h"
static int fd, closed;
static int32_t nsend(void *b, uint32_t n) { ssize_t r = send(fd, b, n, MSG_DONTWAIT); if (r < 0) return errno == EAGAIN ? 0 : -1; return (int32_t)r; }
static int32_t nrecv(void *b, uint32_t n) { ssize_t r = recv(fd, b, n, MSG_DONTWAIT); if (r == 0) { closed = 1; return 0; } if (r < 0) return errno == EAGAIN ? 0 : -1; return (int32_t)r; }
static char resp[1 << 20]; static size_t rlen;
static void in(const uint8_t *d, uint32_t n) { if (rlen + n < sizeof resp) { memcpy(resp + rlen, d, n); rlen += n; } }
int main(int argc, char **argv)
{
    static uint8_t blob[1 << 20], idx[1 << 16]; FILE *f = fopen(argv[1], "rb"); size_t bl = fread(blob, 1, sizeof blob, f); fclose(f);
    int port = atoi(argv[2]); const char *host = argv[3];
    int rounds;
    printf("anchors %d\n", wtls_anchors(blob, (uint32_t)bl, idx, sizeof idx));
    {   time_t t = time(0); struct tm *g = gmtime(&t);
        if (argc > 4) wtls_time(wtls_days(atoi(argv[4]), 1, 1), 0);
        else wtls_time(wtls_days(g->tm_year + 1900, g->tm_mon + 1, g->tm_mday), (uint32_t)(g->tm_hour * 3600 + g->tm_min * 60 + g->tm_sec)); }
    for (rounds = 0; rounds < 2; ++rounds) {
        struct sockaddr_in a; char req[256]; uint32_t done = 0; int r = 1, spins = 0;
        uint8_t seed[32]; int k; for (k = 0; k < 32; ++k) seed[k] = (uint8_t)rand();
        fd = socket(AF_INET, SOCK_STREAM, 0); memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(0x7f000001);
        if (connect(fd, (struct sockaddr *)&a, sizeof a)) { perror("connect"); return 2; }
        closed = 0; rlen = 0;
        snprintf(req, sizeof req, "GET / HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", host);
        if (wtls_start(host, seed, 32) < 0) { printf("start err %d\n", wtls_error()); return 3; }
        while (spins < 2000000) {
            r = wtls_pump(nsend, nrecv, (const uint8_t *)req, (uint32_t)strlen(req), &done, in, closed);
            if (r < 0 || r == 2) break;
            if (!r) { usleep(1000); ++spins; }
        }
        printf("round %d: result %d err %d (%s) hs %d resumed %d cipher %s, %zu bytes: %.40s\n", rounds, r, wtls_error(), r < 0 ? wtls_error_text(wtls_error()) : "-",
               wtls_handshake_done(), wtls_resumed(), wtls_cipher(), rlen, resp);
        close(fd);
        if (r < 0) return 1;
    }
    return 0;
}
