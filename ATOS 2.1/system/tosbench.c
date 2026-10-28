/* TOSBENCH.PRG - speed of a TOS environment, comparable with a real ST.
 *
 * A plain GEM .PRG, so the very same binary runs on a reference machine
 * (Hatari ST/Mega STE at 8 or 16 MHz with EmuTOS) and inside the ATOS world.
 * Every test runs for TEST_TICKS of the 200 Hz system timer (_hz_200), so the
 * numbers are "work per second of the machine's own clock".  Results go to
 * C:\BENCH.TXT (one "name value" line per test) and to an alert box.
 *
 *   cpu     outer loops of {move.w #99,d0; dbra} per s  (68000: ~1052 cycles each)
 *   mem     KB/s copied (16 KB block, movem.l 48 bytes per step)
 *   text    v_gtext() calls per s (40 characters, system font)
 *   bar     v_bar() 200x100 fills per s
 *   blit    vro_cpyfm() 320x200 screen-to-screen copies per s
 *   disk    KB/s: Fwrite 512 KB + Fread 512 KB on C:
 */
typedef signed long int32_t;
typedef unsigned long uint32_t;
typedef unsigned short uint16_t;
typedef short int16_t;
typedef unsigned char uint8_t;
typedef unsigned long uintptr_t;

#define TEST_TICKS 400u          /* 2 s of _hz_200 */

static volatile uint32_t *hz200_ptr(void) { uintptr_t p = 0x4BA; __asm__("" : "+d"(p)); return (volatile uint32_t *)p; }
#define hz200 (hz200_ptr())

/* ---- GEMDOS / XBIOS ---------------------------------------------------- */
static int32_t fcreate(const char *n)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.w #0,-(%%sp)\n\tmove.l %1,-(%%sp)\n\tmove.w #0x3c,-(%%sp)\n\ttrap #1\n\taddq.l #8,%%sp"
                         : "=r"(r) : "r"(n) : "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}
static int32_t fopen_r(const char *n)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.w #0,-(%%sp)\n\tmove.l %1,-(%%sp)\n\tmove.w #0x3d,-(%%sp)\n\ttrap #1\n\taddq.l #8,%%sp"
                         : "=r"(r) : "r"(n) : "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}
static int32_t frw(int16_t fn, int16_t h, int32_t len, void *buf)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tmove.w %3,-(%%sp)\n\tmove.w %4,-(%%sp)\n\ttrap #1\n\tlea 12(%%sp),%%sp"
                         : "=r"(r) : "r"(buf), "r"(len), "r"((int32_t)h), "r"((int32_t)fn)
                         : "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}
static void fclose_h(int16_t h)
{
    __asm__ __volatile__("move.w %0,-(%%sp)\n\tmove.w #0x3e,-(%%sp)\n\ttrap #1\n\taddq.l #4,%%sp"
                         :: "r"((int32_t)h) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}

/* ---- AES / VDI --------------------------------------------------------- */
static int16_t control[12], intin[128], intout[128], ptsin[128], ptsout[128];
static int16_t global[15], aintin[16], aintout[16], acontrol[5];
static void *addrin[4], *addrout[2];
static void *aespb[6] = { acontrol, global, aintin, aintout, addrin, addrout };
static void *vdipb[5] = { control, intin, ptsin, intout, ptsout };

static void aes(int16_t op, int16_t ni, int16_t no, int16_t ai)
{
    acontrol[0] = op; acontrol[1] = ni; acontrol[2] = no; acontrol[3] = ai; acontrol[4] = 0;
    __asm__ __volatile__("move.l %0,%%d1\n\tmove.w #200,%%d0\n\ttrap #2"
                         :: "r"(aespb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}
static void vdi(int16_t op, int16_t np, int16_t ni, int16_t handle)
{
    control[0] = op; control[1] = np; control[3] = ni; control[6] = handle;
    __asm__ __volatile__("move.l %0,%%d1\n\tmove.w #115,%%d0\n\ttrap #2"
                         :: "r"(vdipb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}

/* No libgcc in a .PRG (its debug relocations break mk_tosprg): plain
   shift-subtract division. */
static uint32_t udiv(uint32_t n, uint32_t d)
{
    uint32_t q = 0, bit = 1;
    if (d == 0) return 0;
    while (d < n && !(d & 0x80000000UL)) { d <<= 1; bit <<= 1; }
    while (bit) { if (n >= d) { n -= d; q |= bit; } d >>= 1; bit >>= 1; }
    return q;
}

/* ---- time -------------------------------------------------------------- */
/* User mode (AES/VDI tests): _hz_200 is in protected low memory, so it is read
   through Supexec - the same cost on every machine, so the comparison holds. */
static int32_t read_hz200(void) { return (int32_t)*hz200; }
static uint32_t ticks(void)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.w #38,-(%%sp)\n\ttrap #14\n\taddq.l #6,%%sp"
                         : "=r"(r) : "r"(read_hz200) : "d1", "d2", "a0", "a1", "a2", "memory");
    return (uint32_t)r;
}
static uint32_t wait_edge_user(void)
{
    uint32_t t = ticks(), u;
    while ((u = ticks()) == t)
        ;
    return u;
}
/* ---- tests ------------------------------------------------------------- */

/* cpu: 10 x {move.w #99,d0; dbra} between two clock reads (~10500 cycles on
   a 68000); reported per second as single loops, like before. */
static uint32_t test_cpu(void)
{
    uint32_t n = 0, end = wait_edge_user() + TEST_TICKS;
    while (ticks() < end) {
        __asm__ __volatile__("moveq #9,%%d1\n2:\tmove.w #99,%%d0\n1:\tdbra %%d0,1b\n\tdbra %%d1,2b" ::: "d0", "d1");
        n += 10u;
    }
    return (n >> 1);
}

static uint32_t buf_a[4096], buf_b[4096];      /* 16 KB each */

/* copy_16k(src, dst): 341 x movem.l of 48 bytes, all registers preserved. */
void copy_16k(const void *src, void *dst);
__asm__(
    "\t.text\n\t.globl copy_16k\ncopy_16k:\n"
    "\tmovem.l %d2-%d7/%a2-%a6,-(%sp)\n"
    "\tmove.l 48(%sp),%a0\n\tmove.l 52(%sp),%a1\n\tmove.w #340,%d7\n"
    "1:\tmovem.l (%a0)+,%d0-%d6/%a2-%a6\n\tmovem.l %d0-%d6/%a2-%a6,(%a1)\n\tlea 48(%a1),%a1\n\tdbra %d7,1b\n"
    "\tmovem.l (%sp)+,%d2-%d7/%a2-%a6\n\trts\n");

static uint32_t test_mem(void)
{
    uint32_t n = 0, end = wait_edge_user() + TEST_TICKS;
    while (ticks() < end) {
        copy_16k(buf_a, buf_b);
        ++n;
    }
    return (n * 16u) >> 1;     /* KB/s (341 * 48 = 16368 B) */
}

static int16_t vh;

static uint32_t test_text(void)
{
    static const char s[] = "TOSBENCH 0123456789 ABCDEFGHIJ abcdefghij";
    uint32_t n = 0, end; int16_t i;
    for (i = 0; i < 40; ++i) intin[i] = (uint8_t)s[i];
    end = wait_edge_user() + TEST_TICKS;
    while (ticks() < end) {
        ptsin[0] = 8; ptsin[1] = (int16_t)(40 + (n & 15u) * 16u);
        vdi(8, 1, 40, vh);
        ++n;
    }
    return (n >> 1);
}

static uint32_t test_bar(void)
{
    uint32_t n = 0, end;
    intin[0] = 2; vdi(23, 0, 1, vh);          /* vsf_interior: pattern */
    intin[0] = 1; vdi(24, 0, 1, vh);          /* vsf_style 1 */
    end = wait_edge_user() + TEST_TICKS;
    while (ticks() < end) {
        ptsin[0] = (int16_t)(20 + (n & 15u) * 8u); ptsin[1] = 60;
        ptsin[2] = (int16_t)(ptsin[0] + 199); ptsin[3] = 159;
        control[5] = 1;                        /* v_bar = GDP 1 */
        vdi(11, 2, 0, vh);
        ++n;
    }
    control[5] = 0;
    return (n >> 1);
}

static uint32_t test_blit(void)
{
    static int32_t mfdb[2][5];                 /* two empty MFDBs = the screen */
    uint32_t n = 0, end;
    mfdb[0][0] = 0; mfdb[1][0] = 0;
    end = wait_edge_user() + TEST_TICKS;
    while (ticks() < end) {
        intin[0] = 3;                          /* S_ONLY */
        ptsin[0] = 0; ptsin[1] = 40; ptsin[2] = 319; ptsin[3] = 239;
        ptsin[4] = 320; ptsin[5] = 40; ptsin[6] = 639; ptsin[7] = 239;
        control[7] = (int16_t)((uint32_t)mfdb[0] >> 16); control[8] = (int16_t)(uint32_t)mfdb[0];
        control[9] = (int16_t)((uint32_t)mfdb[1] >> 16); control[10] = (int16_t)(uint32_t)mfdb[1];
        vdi(109, 4, 1, vh);
        ++n;
    }
    return (n >> 1);
}

static uint32_t test_disk(void)
{
    static const char name[] = "C:\\BENCH.TMP";
    uint32_t t0, t1, i; int32_t h;
    t0 = wait_edge_user();
    h = fcreate(name);
    if (h < 0) return 0;
    for (i = 0; i < 32u; ++i) frw(0x40, (int16_t)h, 16384, buf_a);
    fclose_h((int16_t)h);
    h = fopen_r(name);
    if (h < 0) return 0;
    for (i = 0; i < 32u; ++i) frw(0x3f, (int16_t)h, 16384, buf_b);
    fclose_h((int16_t)h);
    t1 = ticks();
    if (t1 == t0) t1 = t0 + 1;
    return udiv(1024u * 200u, t1 - t0);             /* KB/s over write+read */
}

/* ---- output ------------------------------------------------------------ */
static char out[512];
static uint32_t outn;
static void put(const char *s) { while (*s && outn < sizeof out - 1) out[outn++] = *s++; }
static void putnum(uint32_t v)
{
    char t[12]; int i = 0;
    do { uint32_t q = udiv(v, 10u); t[i++] = (char)('0' + (v - ((q << 3) + (q << 1)))); v = q; } while (v);
    while (i) { if (outn < sizeof out - 1) out[outn++] = t[--i]; }
}
static void line(const char *k, uint32_t v) { put(k); put(" "); putnum(v); put("\r\n"); }

void _tos_main(void)
{
    uint32_t cpu, mem, text, bar, blit, disk; int32_t h; int16_t i;
    char alert[160]; uint32_t a = 0;

    aes(10, 0, 1, 0);                            /* appl_init */
    aes(77, 0, 5, 0); vh = aintout[0];           /* graf_handle */
    for (i = 0; i < 10; ++i) intin[i] = 1;
    intin[10] = 2;
    vdi(100, 0, 11, vh); vh = control[6];        /* v_opnvwk */
    aintin[0] = 1; aes(107, 1, 1, 0);            /* wind_update(BEG_UPDATE) */

    cpu = test_cpu();
    mem = test_mem();
    text = test_text();
    bar = test_bar();
    blit = test_blit();
    disk = test_disk();

    aintin[0] = 0; aes(107, 1, 1, 0);           /* wind_update(END_UPDATE) */
    line("cpu", cpu); line("mem_kbs", mem); line("text", text);
    line("bar", bar); line("blit", blit); line("disk_kbs", disk);
    h = fcreate("C:\\BENCH.TXT");
    if (h >= 0) { frw(0x40, (int16_t)h, (int32_t)outn, out); fclose_h((int16_t)h); }

    {   static const char *const k[6] = { "cpu ", " mem ", "|text ", " bar ", "|blit ", " disk " };
        uint32_t v[6]; const char *p = "[1][TOSBENCH|"; uint32_t j;
        v[0] = cpu; v[1] = mem; v[2] = text; v[3] = bar; v[4] = blit; v[5] = disk;
        outn = 0; put(p);
        for (j = 0; j < 6u; ++j) { put(k[j]); putnum(v[j]); }
        put("][ OK ]");
        for (j = 0; j < outn; ++j) alert[j] = out[j];
        alert[outn] = 0; a = outn; (void)a; }
    aintin[0] = 1; addrin[0] = alert; aes(52, 1, 1, 1);   /* form_alert */
    vdi(101, 0, 0, vh);                           /* v_clsvwk */
    aes(19, 0, 1, 0);                             /* appl_exit */
}
