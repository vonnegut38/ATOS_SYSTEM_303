/* TOSCOUNT.TOS - test wielu programow TOS naraz (punkt 2 wielozadaniowosci).
 *
 * Wypisuje "TOSCOUNT <tag> <licznik>" przez ok. 20 s (zegar GEMDOS Tgettime,
 * rozdzielczosc 2 s), a na koncu zapisuje w swoim folderze plik CNT<tag>.TXT:
 * "<tag> START <czas> END <czas> COUNT <n>".  Dwa takie pliki z nakladajacymi
 * sie przedzialami START..END dowodza, ze oba programy dzialaly jednoczesnie.
 * <tag> = pierwszy znak linii polecen (domyslnie 'A').
 */
typedef signed long int32_t;
typedef unsigned long uint32_t;
typedef unsigned short uint16_t;
typedef short int16_t;
typedef unsigned char uint8_t;

extern uint32_t tos_prg_basepage;

static int32_t gemdos_w(int16_t fn)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.w %1,-(%%sp)\n\ttrap #1\n\taddq.l #2,%%sp"
                         : "=r"(r) : "r"((int32_t)fn) : "d1","d2","a0","a1","a2","memory");
    return r;
}
static void cconws(const char *s)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.w #9,-(%%sp)\n\ttrap #1\n\taddq.l #6,%%sp"
                         : "=r"(r) : "r"((int32_t)(uint32_t)s) : "d1","d2","a0","a1","a2","memory");
    (void)r;
}
static int32_t fcreate(const char *name)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.w #0,-(%%sp)\n\tmove.l %1,-(%%sp)\n\tmove.w #0x3c,-(%%sp)\n\ttrap #1\n\taddq.l #8,%%sp"
                         : "=r"(r) : "r"((int32_t)(uint32_t)name) : "d1","d2","a0","a1","a2","memory");
    return r;
}
static int32_t fwrite_(int16_t h, uint32_t n, const void *buf)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.l %3,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tmove.w %1,-(%%sp)\n\tmove.w #0x40,-(%%sp)\n\ttrap #1\n\tlea 12(%%sp),%%sp"
                         : "=r"(r) : "r"((int32_t)h), "r"((int32_t)n), "r"((int32_t)(uint32_t)buf) : "d1","d2","a0","a1","a2","memory");
    return r;
}
static void fclose_(int16_t h)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.w %1,-(%%sp)\n\tmove.w #0x3e,-(%%sp)\n\ttrap #1\n\taddq.l #4,%%sp"
                         : "=r"(r) : "r"((int32_t)h) : "d1","d2","a0","a1","a2","memory");
    (void)r;
}
/* Tgettime: bity 15..11 godzina, 10..5 minuta, 4..0 sekunda/2 -> sekundy od polnocy */
static uint32_t now_s(void)
{
    uint32_t t = (uint32_t)gemdos_w(0x2c) & 0xffffu;
    return ((t >> 11) & 31u) * 3600u + ((t >> 5) & 63u) * 60u + (t & 31u) * 2u;
}
static char *put(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }
static char *putnum(char *d, uint32_t v)
{
    char t[11]; int i = 0;
    do { uint32_t q = 0, r = v; while (r >= 10u) { r -= 10u; ++q; } t[i++] = (char)('0' + r); v = q; } while (v);
    while (i) *d++ = t[--i];
    *d = 0; return d;
}

int _tos_main(void)
{
    const uint8_t *bp = (const uint8_t *)tos_prg_basepage;
    char tag = 'A', line[48], *p, name[12];
    uint32_t start, end, count = 0, spin;
    volatile uint32_t sink = 0;
    int16_t h;
    if (bp && bp[0x80] && bp[0x81] > ' ') tag = (char)bp[0x81];
    else if (bp && bp[0x80] > 1 && bp[0x82] > ' ') tag = (char)bp[0x82];
    if (tag >= 'a' && tag <= 'z') tag = (char)(tag - 32);
    start = end = now_s();
    while (end - start < 20u && end >= start) {
        for (spin = 0; spin < 20000u; ++spin) sink += spin;
        ++count;
        p = put(line, "TOSCOUNT ");
        *p++ = tag; *p = 0;
        p = put(p, " ");
        p = putnum(p, count);
        put(p, "\r\n");
        cconws(line);
        end = now_s();
    }
    p = put(name, "CNT"); *p++ = tag; put(p, ".TXT");
    p = line; *p++ = tag;
    p = put(p, " START "); p = putnum(p, start);
    p = put(p, " END "); p = putnum(p, end);
    p = put(p, " COUNT "); p = putnum(p, count);
    p = put(p, "\r\n");
    h = (int16_t)fcreate(name);
    if (h >= 0) { fwrite_(h, (uint32_t)(p - line), line); fclose_(h); }
    (void)sink;
    return 0;
}
