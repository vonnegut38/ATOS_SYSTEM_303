/* TOSTASK.PRG - the launcher scenario: Mshrink yourself, then Pexec a child.
 *
 * This is what every real TOS launcher, installer and overlay loader does, and
 * it could not work here:
 *   - Mshrink() only lowered a limit; it did not release the tail of the TPA,
 *     so the child got zero bytes and Pexec failed with -6;
 *   - Pexec() passed the PASCAL command line straight to a C-string API, so the
 *     child's tail began with the length byte (and the bogus "GEMDOS fn
 *     281/309/338" calls in older logs came from that same path).
 *
 * The program moves its stack into its own BSS before shrinking (a shrinking
 * program cannot keep using a stack that lives in the released tail), shrinks
 * to 32 KB, runs \SYSTEM\TEST\TOSARG.PRG with the tail " ARG " and checks that
 * Pexec returns the child's exit code 7 and that the child saw the exact tail.
 *
 * Published (LONG, big-endian):
 *   0x8B0 magic "TASK"        0x8B4 Mshrink result  0x8B8 Pexec result
 *   0x8BC DONE 0x900D         0x8C0 own p_cmdlin length
 *   0x8C4.. own p_cmdlin bytes (native launch: " <args>" or empty)
 */
typedef signed long int32_t;
typedef unsigned char uint8_t;
typedef unsigned long uintptr_t;
typedef unsigned long uint32_t;
typedef unsigned short uint16_t;
typedef short int16_t;

extern uint32_t tos_prg_basepage;
extern void tostask_call_on_stack(void *newsp, void (*fn)(void));

static void wr32(uint32_t a, uint32_t v)
{
    __asm__ __volatile__("move.l %1,%0@" : : "a"((void *)a), "d"(v) : "memory");
}
static void wr8(uint32_t a, uint8_t v)
{
    __asm__ __volatile__("move.b %1,%0@" : : "a"((void *)a), "d"((uint32_t)v) : "memory");
}
static void pterm(int16_t code)
{
    __asm__ __volatile__("move.w %0,-(%%sp)\n\t"
                         "move.w #0x4c,-(%%sp)\n\t"
                         "trap #1"
                         : : "r"((int32_t)code)
                         : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
    for (;;) {}
}
/* Mshrink(0, block, size): the dummy first argument is a WORD in the GEMDOS
   ABI (EmuTOS xsetblk(int n, void *blk, long len)), so the arguments occupy
   2+4+4 = 10 bytes, not 12.  Pushing three LONGs shifted blk/len by two bytes
   and the persona answered EIMBA (-40) for a perfectly valid block. */
static int32_t gdos_mshrink(uint32_t block, uint32_t size)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\t"   /* size LONG */
                         "move.l %2,-(%%sp)\n\t"   /* block LONG */
                         "move.w #0,-(%%sp)\n\t"   /* dummy WORD */
                         "move.w #0x4a,-(%%sp)\n\t"
                         "trap #1\n\t"
                         "add.l #12,%%sp"
                         : "=r"(r)
                         : "r"((int32_t)size), "r"((int32_t)block)
                         : "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}
/* Pexec(mode WORD, path LONG, cmdline LONG, env LONG): push env, tail, path,
   mode, function - 16 bytes in total. */
static int32_t gdos_pexec(int16_t mode, const char *path, const void *tail, const void *env)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\t"
                         "move.l %2,-(%%sp)\n\t"
                         "move.l %3,-(%%sp)\n\t"
                         "move.w %4,-(%%sp)\n\t"
                         "move.w #0x4b,-(%%sp)\n\t"
                         "trap #1\n\t"
                         "add.l #16,%%sp"
                         : "=r"(r)
                         : "r"((int32_t)(uint32_t)env), "r"((int32_t)(uint32_t)tail),
                           "r"((int32_t)(uint32_t)path), "r"((int32_t)mode)
                         : "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}

static uint8_t task_stack[8192] __attribute__((aligned(4)));
static const char child_path[] = "\\SYSTEM\\TEST\\TOSARG.PRG";
/* Pascal tail: length first, text " ARG " (leading blank is the TOS form). */
static const uint8_t pascal_tail[6] = { 5u, ' ', 'A', 'R', 'G', ' ' };

static void run_body(void)
{
    uint32_t base = tos_prg_basepage;
    int32_t shrink, pexec;

    /* 32 KB keeps text+data+bss+this program's private stack; everything above
       is handed to the child. */
    shrink = gdos_mshrink(base, 0x8000);
    pexec = gdos_pexec(0, child_path, pascal_tail, (const void *)0);
    wr32(0x8B4u, (uint32_t)shrink);
    wr32(0x8B8u, (uint32_t)pexec);
    wr32(0x8B0u, 0x5441534Bu);            /* "TASK" */
    wr32(0x8BCu, 0x900Du);
    pterm(0);
}

int _tos_main(void)
{
    uint8_t *bp = (uint8_t *)(uintptr_t)tos_prg_basepage;
    uint32_t n = bp ? (uint32_t)bp[0x80] : 0xFFu, k;

    wr32(0x8B0u, 0u);
    wr32(0x8BCu, 0u);
    wr32(0x8E0u, tos_prg_basepage);   /* diagnostic: what a3 actually gave us */
    wr32(0x8C0u, n);
    for (k = 0u; k < 16u; ++k)
        wr8(0x8C4u + k, (bp && k < n) ? (uint8_t)bp[0x81u + k] : (uint8_t)0u);

    tostask_call_on_stack(task_stack + sizeof(task_stack) - 8u, run_body);
    /* run_body() never returns (Pterm); reaching here would mean the stack
       switch failed. */
    wr32(0x8BCu, 0xBAD0u);
    return 1;
}
