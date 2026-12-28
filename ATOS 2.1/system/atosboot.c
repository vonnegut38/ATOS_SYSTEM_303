/* ATOSBOOT.PRG - start ATOS from the AUTO folder of a ROM TOS or EmuTOS.
 *
 * For a Mega ST with an 030 card whose ROM holds TOS/EmuTOS (TF536 or
 * PAK68/3 + FRAK): the machine boots its own TOS, which runs this program
 * from \AUTO.  It loads \AUTO\ATOSBIOS.IMG - the ATOS BIOS linked to run
 * from the start of TT-RAM (0x01000000, linker/tt-bios.ld) - copies it
 * there, switches off the PMMU, the caches and every interrupt source,
 * pulses RESET (MFP, YM, ACIA, FDC/DMA as the reset button) and jumps to the
 * BIOS's reset entry.  From then on the machine boots as if the ATOS BIOS
 * were in ROM; the kernel keeps the first 256 KB of TT-RAM for it.
 * Alternate held during the AUTO run: stay in TOS.
 */
typedef signed long int32_t;
typedef unsigned long uint32_t;
typedef short int16_t;
typedef unsigned char uint8_t;

#define BIOS_BASE 0x01000000UL
#define BIOS_SIZE 262144UL

static int32_t gd3(int16_t fn, int32_t a, int32_t b, int32_t c, int kind)
{
    register int32_t r __asm__("d0");
    if (kind == 0)          /* fn, l */
        __asm__ __volatile__("move.l %1,-(%%sp)\n\tmove.w %2,-(%%sp)\n\ttrap #1\n\taddq.l #6,%%sp"
            : "=r"(r) : "r"(a), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
    else if (kind == 1)     /* fn, l, w */
        __asm__ __volatile__("move.w %2,-(%%sp)\n\tmove.l %1,-(%%sp)\n\tmove.w %3,-(%%sp)\n\ttrap #1\n\taddq.l #8,%%sp"
            : "=r"(r) : "r"(a), "r"(b), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
    else if (kind == 2)     /* fn, w, l, l */
        __asm__ __volatile__("move.l %3,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tmove.w %1,-(%%sp)\n\tmove.w %4,-(%%sp)\n\ttrap #1\n\tlea 12(%%sp),%%sp"
            : "=r"(r) : "r"(a), "r"(b), "r"(c), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
    else if (kind == 4)     /* fn */
        __asm__ __volatile__("move.w %1,-(%%sp)\n\ttrap #1\n\taddq.l #2,%%sp"
            : "=r"(r) : "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
    else                    /* fn, w */
        __asm__ __volatile__("move.w %1,-(%%sp)\n\tmove.w %2,-(%%sp)\n\ttrap #1\n\taddq.l #4,%%sp"
            : "=r"(r) : "r"(a), "r"((int32_t)fn) : "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}
#define Cconws(s)      gd3(0x09, (int32_t)(s), 0, 0, 0)
#define Fopen(n)       gd3(0x3d, (int32_t)(n), 0, 0, 1)
#define Fread(h, l, b) gd3(0x3f, (h), (int32_t)(l), (int32_t)(b), 2)
#define Fclose(h)      gd3(0x3e, (h), 0, 0, 3)
#define Cconin()       gd3(0x01, 0, 0, 0, 4)

static int32_t kbshift(void)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.w #-1,-(%%sp)\n\tmove.w #11,-(%%sp)\n\ttrap #13\n\taddq.l #4,%%sp"
        : "=r"(r) :: "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}

static uint8_t image[BIOS_SIZE];
static volatile int32_t tt_ok;

/* Supervisor (XBIOS Supexec): is there RAM at 0x01000000?  A bus error
   means no TT-RAM (a 68000 or a card without Fast-RAM). */
static int32_t probe_tt(void)
{
    __asm__ __volatile__(
        "move.w  %%sr,-(%%sp)\n\t"
        "ori.w   #0x0700,%%sr\n\t"
        "move.l  0x8.w,-(%%sp)\n\t"
        "move.l  %%sp,%%a1\n\t"
        "lea     1f(%%pc),%%a0\n\t"
        "move.l  %%a0,0x8.w\n\t"
        "clr.l   %0\n\t"
        "move.l  0x01000000,%%d0\n\t"
        "move.l  #0x41544f53,0x01000000\n\t"
        "cmp.l   #0x41544f53,0x01000000\n\t"
        "bne.s   2f\n\t"
        "move.l  %%d0,0x01000000\n\t"
        "moveq   #1,%%d1\n\t"
        "move.l  %%d1,%0\n\t"
        "bra.s   2f\n"
        "1:\n\t"
        "move.l  %%a1,%%sp\n"
        "2:\n\t"
        "move.l  (%%sp)+,0x8.w\n\t"
        "move.w  (%%sp)+,%%sr"
        : "=m"(tt_ok) :: "d0", "d1", "a0", "a1", "memory", "cc");
    return 0;
}

/* _CPU cookie (30, 40, 60); read in supervisor mode by cookie_cpu(). */
static volatile int32_t cpu_type = 30;
static int32_t cookie_cpu(void)
{
    uint32_t *volatile *p_cookies = (uint32_t *volatile *)0x5a0UL;
    uint32_t *jar;
    __asm__ ("" : "+a"(p_cookies));
    jar = *p_cookies;
    if (jar)
        for (; jar[0]; jar += 2)
            if (jar[0] == 0x5f435055UL) {      /* '_CPU' */
                cpu_type = (int32_t)jar[1];
                break;
            }
    return 0;
}

/* Supervisor, never returns: copy, PMMU/caches off, RESET, jump.
   68030: PMOVE to TC/TT0/TT1.  68040/68060 (Aramis): those opcodes are
   F-line traps there, so MOVEC to TC/ITT/DTT and CINVA instead. */
static int32_t takeover(void)
{
    if (cpu_type >= 40)
        __asm__ __volatile__(
            "move.w  #0x2700,%%sr\n\t"
            "move.l  %0,%%a0\n\t"
            "move.l  #0x01000000,%%a1\n\t"
            "move.l  #65535,%%d0\n"
            "1:\n\t"
            "move.l  (%%a0)+,(%%a1)+\n\t"
            "dbra    %%d0,1b\n\t"
            ".word   0xf4f8\n\t"             /* cpusha bc: push dirty lines */
            "moveq   #0,%%d0\n\t"
            ".long   0x4e7b0002\n\t"         /* movec d0,cacr: caches off */
            ".word   0xf4d8\n\t"             /* cinva bc */
            ".long   0x4e7b0003\n\t"         /* movec d0,tc: MMU off */
            ".long   0x4e7b0004\n\t"         /* movec d0,itt0 */
            ".long   0x4e7b0005\n\t"         /* movec d0,itt1 */
            ".long   0x4e7b0006\n\t"         /* movec d0,dtt0 */
            ".long   0x4e7b0007\n\t"         /* movec d0,dtt1 */
            ".word   0xf518\n\t"             /* pflusha (040/060) */
            ".long   0x4e7b0801\n\t"         /* movec d0,vbr */
            "clr.b   0xfffffa07.w\n\t"
            "clr.b   0xfffffa09.w\n\t"
            "clr.l   0x426.w\n\t"
            "reset\n\t"
            "lea     0x8000.w,%%sp\n\t"
            "move.l  0x01000004,%%a0\n\t"
            "jmp     (%%a0)"
            :: "r"(image) : "d0", "a0", "a1", "memory");
    __asm__ __volatile__(
        "move.w  #0x2700,%%sr\n\t"
        "move.l  %0,%%a0\n\t"
        "move.l  #0x01000000,%%a1\n\t"
        "move.l  #65535,%%d0\n"            /* 262144 / 4 - 1 */
        "1:\n\t"
        "move.l  (%%a0)+,(%%a1)+\n\t"
        "dbra    %%d0,1b\n\t"
        "move.l  #0x0808,%%d0\n\t"         /* caches off and cleared */
        ".long   0x4e7b0002\n\t"           /* movec d0,cacr */
        "clr.l   -(%%sp)\n\t"
        "move.l  %%sp,%%a0\n\t"
        ".long   0xf0104000\n\t"           /* pmove (a0),tc: PMMU off */
        ".long   0xf0100800\n\t"           /* pmove (a0),tt0 */
        ".long   0xf0100c00\n\t"           /* pmove (a0),tt1 */
        ".long   0xf0002400\n\t"           /* pflusha */
        "moveq   #0,%%d0\n\t"
        ".long   0x4e7b0801\n\t"           /* movec d0,vbr */
        "clr.b   0xfffffa07.w\n\t"         /* MFP: nothing enabled */
        "clr.b   0xfffffa09.w\n\t"
        "clr.l   0x426.w\n\t"              /* no reset hook of the old TOS */
        "reset\n\t"
        "lea     0x8000.w,%%sp\n\t"
        "move.l  0x01000004,%%a0\n\t"      /* BIOS header +4: reset entry */
        "jmp     (%%a0)"
        :: "r"(image) : "d0", "a0", "a1", "memory");
    return 0;
}

static void fail(const char *m)
{
    Cconws(m);
    Cconws("ATOSBOOT: press a key to continue in TOS.\r\n");
    Cconin();
}

static void supexec(int32_t (*f)(void))
{
    __asm__ __volatile__("move.l %0,-(%%sp)\n\tmove.w #38,-(%%sp)\n\ttrap #14\n\taddq.l #6,%%sp"
                         :: "r"(f) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}

void _tos_main(void)
{
    int32_t h, n;
    Cconws("\r\nATOSBOOT: ATOS BIOS from AUTO (Alternate = stay in TOS)\r\n");
    if (kbshift() & 0x08) {
        Cconws("ATOSBOOT: Alternate held - staying in TOS.\r\n");
        return;
    }
    supexec(probe_tt);
    if (!tt_ok) {
        fail("ATOSBOOT: no TT/Fast-RAM at 0x01000000 - staying in TOS.\r\n");
        return;
    }
    h = Fopen("\\AUTO\\ATOSBIOS.IMG");
    if (h < 0) {
        fail("ATOSBOOT: \\AUTO\\ATOSBIOS.IMG not found.\r\n");
        return;
    }
    n = Fread(h, BIOS_SIZE, image);
    Fclose(h);
    if (n != (int32_t)BIOS_SIZE || image[0x2c] != 'A' || image[0x2d] != 'S' ||
        image[0x2e] != 'F' || image[0x2f] != 'W' ||
        image[4] != 0x01 || image[5] != 0x00) {
        fail("ATOSBOOT: ATOSBIOS.IMG is not a TT-RAM ATOS BIOS.\r\n");
        return;
    }
    supexec(cookie_cpu);
    Cconws("ATOSBOOT: starting ATOS...\r\n");
    supexec(takeover);
}
