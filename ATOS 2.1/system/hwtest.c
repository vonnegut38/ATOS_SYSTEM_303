/* HWTEST.TOS - drive H: write test for the windowed TOS world (step 3).
 *
 * Run from a folder on the ATOS desktop (that folder is H:).  Every GEMDOS
 * result goes to r[] at 0x03F00700 (host table area, read by the probe):
 *   r0  'HWT0' while running, 'HWOK' at the end
 *   r1  Fcreate OUT.TXT       r2  Fwrite 40000     r3  Fclose
 *   r4  Fopen OUT.TXT,0       r5  Fread 40000      r6  compare errors
 *   r7  Fopen OUT.TXT,2       r8  Fseek 0,h,2      r9  Fwrite 100   r10 Fclose
 *   r11 Frename OUT.TXT->OUT2.TXT                  r12 Dcreate SUB
 *   r13 Fcreate SUB\A.TXT     r14 Fdelete SUB\A.TXT r15 Ddelete SUB
 *   r16 Fopen OUT2.TXT,0 + Fseek end (= size: 40100 expected)
 *   r17 Fcreate ..\..\ESCAPE.TXT (must land inside H:, = handle)
 * Read-only folder (no TOS.CFG WRITE=1): r1 = -36 (EACCDN) and so on.
 */
typedef signed long int32_t;
typedef unsigned long uint32_t;
typedef short int16_t;
typedef unsigned char uint8_t;

static int32_t gd(int16_t fn, uint32_t a, uint32_t b, uint32_t c, int sz)
{
    /* sz: argument layout. 0: fn,l(a)  1: fn,l(a),w(b)  2: fn,w(a),l(b),l(c)
       3: fn,w(a)  4: fn,w(0),l(a),l(b)  5: fn,l(a),w(b),w(c) (Fseek: l,w,w) */
    register int32_t r __asm__("d0");
    switch (sz) {
    case 0:
        __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.w %2,-(%%sp)\n\ttrap #1\n\taddq.l #6,%%sp"
            : "=r"(r) : "r"(a), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
        break;
    case 1:
        __asm__ __volatile__("move.w %2,-(%%sp)\n\tmove.l %1,-(%%sp)\n\tmove.w %3,-(%%sp)\n\ttrap #1\n\taddq.l #8,%%sp"
            : "=r"(r) : "r"(a), "r"((int32_t)b), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
        break;
    case 2:
        __asm__ __volatile__("move.l %3,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tmove.w %1,-(%%sp)\n\tmove.w %4,-(%%sp)\n\ttrap #1\n\tlea 12(%%sp),%%sp"
            : "=r"(r) : "r"((int32_t)a), "r"(b), "r"(c), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
        break;
    case 3:
        __asm__ __volatile__("move.w %1,-(%%sp)\n\tmove.w %2,-(%%sp)\n\ttrap #1\n\taddq.l #4,%%sp"
            : "=r"(r) : "r"((int32_t)a), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
        break;
    case 4:
        __asm__ __volatile__("move.l %2,-(%%sp)\n\tmove.l %1,-(%%sp)\n\tclr.w -(%%sp)\n\tmove.w %3,-(%%sp)\n\ttrap #1\n\tlea 12(%%sp),%%sp"
            : "=r"(r) : "r"(a), "r"(b), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
        break;
    default:
        __asm__ __volatile__("move.w %3,-(%%sp)\n\tmove.w %2,-(%%sp)\n\tmove.l %1,-(%%sp)\n\tmove.w %4,-(%%sp)\n\ttrap #1\n\tlea 10(%%sp),%%sp"
            : "=r"(r) : "r"(a), "r"((int32_t)b), "r"((int32_t)c), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
        break;
    }
    return r;
}
#define Fcreate(n)        gd(0x3c, (uint32_t)(n), 0, 0, 1)
#define Fopen(n, m)       gd(0x3d, (uint32_t)(n), (m), 0, 1)
#define Fclose(h)         gd(0x3e, (uint32_t)(h), 0, 0, 3)
#define Fread(h, l, b)    gd(0x3f, (uint32_t)(h), (uint32_t)(l), (uint32_t)(b), 2)
#define Fwrite(h, l, b)   gd(0x40, (uint32_t)(h), (uint32_t)(l), (uint32_t)(b), 2)
#define Fdelete(n)        gd(0x41, (uint32_t)(n), 0, 0, 0)
#define Fseek(o, h, w)    gd(0x42, (uint32_t)(o), (uint32_t)(h), (uint32_t)(w), 5)
#define Dcreate(n)        gd(0x39, (uint32_t)(n), 0, 0, 0)
#define Ddelete(n)        gd(0x3a, (uint32_t)(n), 0, 0, 0)
#define Frename(a, b)     gd(0x56, (uint32_t)(a), (uint32_t)(b), 0, 4)
#define Cconws(s)         gd(0x09, (uint32_t)(s), 0, 0, 0)

static uint8_t buf[40000], back[40000];

/* host table + 0x700: 64 MB TT (TF536) or 16 MB (PAK68/3 + FRAK), told
   apart by the world's alt-RAM top ($5A4) - ATOS include/tt_layout.h */
static uint32_t ramtop_value;
static int32_t read_ramtop(void)
{
    uint32_t v;
    __asm__ __volatile__("move.l 0x5a4.w,%0" : "=d"(v));
    ramtop_value = v;
    return 0;
}

void _tos_main(void)
{
    volatile int32_t *r;
    __asm__ __volatile__("move.l %0,-(%%sp)\n\tmove.w #38,-(%%sp)\n\ttrap #14\n\taddq.l #6,%%sp"
                         :: "r"(read_ramtop) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
    r = (volatile int32_t *)((ramtop_value > 0x01000000UL && ramtop_value <= 0x02000000UL)
                             ? 0x01BE0700UL : 0x03F00700UL);
    int32_t h, i, bad = 0;
    for (i = 0; i < 24; ++i) r[i] = 0x7FFFFFFFL;
    r[0] = 0x48575430L;				/* 'HWT0' */
    Cconws("HWTEST: drive H: write test\r\n");
    for (i = 0; i < 40000; ++i) buf[i] = (uint8_t)(i ^ (i >> 8));
    h = r[1] = Fcreate("H:\\OUT.TXT");
    if (h >= 0) { r[2] = Fwrite(h, 40000, buf); r[3] = Fclose(h); }
    h = r[4] = Fopen("H:\\OUT.TXT", 0);
    if (h >= 0) {
        r[5] = Fread(h, 40000, back);
        for (i = 0; i < 40000; ++i) if (back[i] != buf[i]) ++bad;
        r[6] = bad;
        Fclose(h);
    }
    h = r[7] = Fopen("H:\\OUT.TXT", 2);
    if (h >= 0) { r[8] = Fseek(0, h, 2); r[9] = Fwrite(h, 100, buf); r[10] = Fclose(h); }
    r[11] = Frename("H:\\OUT.TXT", "H:\\OUT2.TXT");
    r[12] = Dcreate("H:\\SUB");
    h = r[13] = Fcreate("H:\\SUB\\A.TXT");
    if (h >= 0) { Fwrite(h, 5, buf); Fclose(h); }
    r[14] = Fdelete("H:\\SUB\\A.TXT");
    r[15] = Ddelete("H:\\SUB");
    h = Fopen("H:\\OUT2.TXT", 0);
    r[16] = h < 0 ? h : Fseek(0, h, 2);
    if (h >= 0) Fclose(h);
    h = r[17] = Fcreate("H:\\..\\..\\ESCAPE.TXT");
    if (h >= 0) Fclose(h);
    Cconws("HWTEST: done\r\n");
    r[0] = 0x48574F4BL;				/* 'HWOK' */
    h = Fopen("H:\\LOOP.FLG", 0);			/* kill test: run until stopped */
    if (h >= 0) {
        Fclose(h);
        for (;;) ++r[20];
    }
}
