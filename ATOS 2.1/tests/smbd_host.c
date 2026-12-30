/* Host test harness for system/smbd_module.c (Linux: buffers below 4 GB via
 * MAP_32BIT are not needed here, the server keeps real pointers).
 *   smbd_host <port> <share-dir> <user> <password> [readonly] [seconds]
 * The FILE service maps "C:\A\B" to <share-dir>/A/B (names upper case). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <strings.h>
#include "../system/smbd_module.c"

static char base[512];
static void host_path(char *o, const char *p)
{
    /* case-insensitive like the ATOS kernel: each component is looked up */
    const char *q = p; char comp[300]; size_t n;
    if (q[0] && q[1] == ':') q += 2;
    snprintf(o, 1024, "%s", base);
    while (*q) {
        DIR *d; struct dirent *e;
        while (*q == '\\') ++q;
        if (!*q) break;
        for (n = 0; *q && *q != '\\' && n < sizeof comp - 1; ++q) comp[n++] = *q;
        comp[n] = 0;
        d = opendir(o);
        if (d) { while ((e = readdir(d))) if (!strcasecmp(e->d_name, comp)) { snprintf(comp, sizeof comp, "%s", e->d_name); break; } closedir(d); }
        n = strlen(o); snprintf(o + n, 1024 - n, "/%s", comp);
    }
}
static uint32_t dos_dt(time_t t)
{
    struct tm *m = gmtime(&t);
    if (m->tm_year < 80) return 0;
    return ((uint32_t)(m->tm_year - 80) << 25) | ((uint32_t)(m->tm_mon + 1) << 21) | ((uint32_t)m->tm_mday << 16) |
           ((uint32_t)m->tm_hour << 11) | ((uint32_t)m->tm_min << 5) | ((uint32_t)m->tm_sec / 2u);
}
static int f_stat(const char *p, uint32_t *size, uint8_t *attr)
{ char h[1024]; struct stat st; host_path(h, p); if (stat(h, &st)) return -1; *size = (uint32_t)st.st_size; *attr = S_ISDIR(st.st_mode) ? 0x10 : 0x20; return 0; }
static int f_list(const char *p, kfiles_list_cb cb, void *ctx)
{
    char h[1024], f[1400]; DIR *d; struct dirent *e; struct stat st;
    host_path(h, p);
    d = opendir(h); if (!d) return -1;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(f, sizeof f, "%s/%s", h, e->d_name);
        if (stat(f, &st)) continue;
        if (!cb(e->d_name, (uint32_t)st.st_size, S_ISDIR(st.st_mode) ? 0x10u : 0x20u, dos_dt(st.st_mtime), ctx)) break;
    }
    closedir(d);
    return 0;
}
static int f_list_long(const char *p, kfiles_list_long_cb cb, void *ctx)
{
    char h[1024], f[1400], sn[13]; DIR *d; struct dirent *e; struct stat st; unsigned n = 0;
    host_path(h, p);
    d = opendir(h); if (!d) return -1;
    while ((e = readdir(d))) {
        size_t i, l = strlen(e->d_name);
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(f, sizeof f, "%s/%s", h, e->d_name);
        if (stat(f, &st)) continue;
        if (l <= 12 && valid83(e->d_name, (uint32_t)l)) { for (i = 0; i <= l; ++i) sn[i] = (char)toupper((unsigned char)e->d_name[i]); }
        else snprintf(sn, sizeof sn, "LONG%04u.LFN", ++n);
        if (!cb(sn, e->d_name, (uint32_t)st.st_size, S_ISDIR(st.st_mode) ? 0x10u : 0x20u, dos_dt(st.st_mtime), ctx)) break;
    }
    closedir(d);
    return 0;
}
static int32_t f_read(const char *p, uint32_t off, void *dst, uint32_t cap)
{ char h[1024]; int fd; ssize_t r; host_path(h, p); fd = open(h, O_RDONLY); if (fd < 0) return -1; r = pread(fd, dst, cap > 4096 ? 4096 : cap, off); close(fd); return (int32_t)r; }
static int f_save(const char *p, const void *src, uint32_t size)
{ char h[1024]; FILE *f; host_path(h, p); f = fopen(h, "wb"); if (!f) return -1; if (size) fwrite(src, 1, size, f); fclose(f); return 0; }
static int f_create(const char *p)
{ char h[1024]; int fd; host_path(h, p); fd = open(h, O_CREAT | O_EXCL | O_WRONLY, 0644); if (fd < 0) return errno == EEXIST ? -3 : -1; close(fd); return 0; }
static int f_mkdir(const char *p)
{ char h[1024]; host_path(h, p); if (mkdir(h, 0755)) return errno == EEXIST ? -3 : -1; return 0; }
static int f_remove(const char *p)
{
    char h[1024]; struct stat st; host_path(h, p);
    if (stat(h, &st)) return -1;
    if (S_ISDIR(st.st_mode)) { if (rmdir(h)) return errno == ENOTEMPTY ? -5 : -7; return 0; }
    return unlink(h) ? -7 : 0;
}
static int f_move(const char *a, const char *b)
{ char h1[1024], h2[1024]; struct stat st; host_path(h1, a); host_path(h2, b); if (!stat(h2, &st)) return -3; return rename(h1, h2) ? -1 : 0; }
static int f_space(uint32_t *t, uint32_t *f, uint32_t *cb)
{ struct statvfs v; if (statvfs(base, &v)) return 0; *cb = 4096; *t = (uint32_t)((uint64_t)v.f_blocks * v.f_frsize / 4096u); *f = (uint32_t)((uint64_t)v.f_bavail * v.f_frsize / 4096u); return 1; }
static kernel_files_service_t fsvc;

/* --- net: sockets ------------------------------------------------------------- */
static int sfd[16];
static uint32_t h_ticks(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 50 + t.tv_nsec / 20000000); }
static uint32_t h_poll_t(void) { return 0; }
static kernel_timer_service_t tsvc;
static void n_poll(void) { usleep(100); }
static int n_listen(uint16_t port)
{
    int f = socket(AF_INET, SOCK_STREAM, 0), one = 1; struct sockaddr_in a;
    setsockopt(f, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(0x7f000001);
    if (bind(f, (void *)&a, sizeof a) || listen(f, 4)) { perror("listen"); return -1; }
    fcntl(f, F_SETFL, O_NONBLOCK); sfd[10] = f; return 110;
}
static int n_accept(int l)
{
    int f, i; (void)l;
    f = accept(sfd[10], 0, 0); if (f < 0) return 0;
    fcntl(f, F_SETFL, O_NONBLOCK);
    for (i = 1; i < 10 && sfd[i]; ++i) {}
    sfd[i] = f; return i;
}
static int n_state(int h) { return sfd[h] ? KNET_TCP_OPEN : KNET_TCP_CLOSED; }
static int32_t n_send(int h, const void *d, uint32_t n) { ssize_t r = send(sfd[h], d, n > 8192 ? 8192 : n, MSG_NOSIGNAL); if (r < 0) return errno == EAGAIN ? 0 : -1; return (int32_t)r; }
static int32_t n_recv(int h, void *d, uint32_t c) { ssize_t r = recv(sfd[h], d, c > 16384 ? 16384 : c, 0); if (r < 0) return errno == EAGAIN ? 0 : -1; if (r == 0) return -1; return (int32_t)r; }
static void n_close(int h) { if (h >= 100) h -= 100; if (h >= 0 && h < 16 && sfd[h]) { close(sfd[h]); sfd[h] = 0; } }
static kernel_net_service_t nsvc;

static const void *find_svc(uint32_t id, uint16_t v)
{ (void)v; if (id == KERNEL_SERVICE_TIMER) return &tsvc; if (id == KERNEL_SERVICE_NET) return &nsvc; if (id == KERNEL_SERVICE_FILES) return &fsvc; return 0; }
static const void *reg;
static int reg_svc(uint32_t id, uint16_t v, const void *s) { (void)id; (void)v; reg = s; return 1; }
static void *h_alloc(uint32_t n, uint32_t a, uint16_t o, uint16_t t, int z) { (void)a; (void)o; (void)t; (void)z; return calloc(1, n); }
static int h_free(void *p, uint16_t o) { (void)o; free(p); return 1; }
static char cfg[512];
static int sfs(const char n[11], uint32_t *s) { (void)n; *s = (uint32_t)strlen(cfg); return 1; }
static int lsf(const char n[11], void *d, uint32_t c, uint32_t *s) { (void)n; (void)c; memcpy(d, cfg, strlen(cfg)); *s = (uint32_t)strlen(cfg); return 1; }

int main(int argc, char **argv)
{
    kernel_module_api_t api; int secs = argc > 6 ? atoi(argv[6]) : 60; time_t end;
    if (argc < 5) return 2;
    snprintf(base, sizeof base, "%s", argv[2]);
    memset(&api, 0, sizeof api);
    api.magic = KERNEL_MODULE_API_MAGIC; api.alloc = h_alloc; api.free = h_free; api.find_service = find_svc; api.register_service = reg_svc;
    api.system_file_size = sfs; api.load_system_file = lsf;
    tsvc.magic = KERNEL_TIMER_MAGIC; tsvc.ticks = h_ticks; tsvc.poll = h_poll_t; tsvc.frequency_hz = 50;
    nsvc.magic = KERNEL_NET_MAGIC; nsvc.size = sizeof nsvc; nsvc.poll = n_poll; nsvc.tcp_state = n_state; nsvc.tcp_send = n_send;
    nsvc.tcp_recv = n_recv; nsvc.tcp_close = n_close; nsvc.tcp_listen = n_listen; nsvc.tcp_accept = n_accept; nsvc.hostname = "MEGAST";
    fsvc.magic = KERNEL_FILES_MAGIC; fsvc.version = 1; fsvc.size = sizeof fsvc; fsvc.stat = f_stat; fsvc.list = f_list; fsvc.read = f_read;
    fsvc.save = f_save; fsvc.create = f_create; fsvc.mkdir = f_mkdir; fsvc.remove = f_remove; fsvc.move = f_move; fsvc.space = f_space;
    if (!getenv("SMBD_SHORT")) fsvc.list_long = f_list_long;
    snprintf(cfg, sizeof cfg, "ENABLE=1\r\nNAME=ATARI\r\nPATH=C:\\\r\nUSER=%s\r\nPASSWORD=%s\r\nREADONLY=%s\r\nPORT=%s\r\n",
             argv[3], argv[4], argc > 5 ? argv[5] : "0", argv[1]);
    if (!smbd_module_main(&api)) { puts("init failed"); return 1; }
    printf("listening\n"); fflush(stdout);
    end = time(0) + secs;
    while (time(0) < end) { ((kernel_smbd_service_t *)reg)->poll(); usleep(500); }
    printf("stats conns %u logons %u failed %u requests %u read %u written %u\n", stats[0], stats[1], stats[2], stats[3], stats[4], stats[5]);
    return 0;
}
