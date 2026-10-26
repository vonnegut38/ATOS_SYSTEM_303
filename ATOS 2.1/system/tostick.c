/* TOSTICK.PRG - do the guest's timer hooks actually get called?
 *
 * Real TOS calls whatever program installed at etv_timer (vector 0x100), and
 * every handler in the _vblqueue list (0x456), 50 times a second each
 * (Tickcal = 20 ms): the hardware timer is 200 Hz, but both of these run on
 * every fourth tick.  ATOS stored the vectors (Setexc works) and ran the
 * queue, but:
 *   - the handler range check accepted only addresses below 0xC00000, so a
 *     handler in the program's own TPA (0x04000000+) was silently skipped;
 *   - the queue was driven by "this function was called", not by "a tick
 *     happened", so a program polling in a loop got one call per trap;
 *   - etv_timer was never called at all.
 * The program installs both hooks in its OWN text (the address is published so
 * the harness can prove it is in the TPA), busy-waits 2 s of _hz_200 and
 * publishes the counts.  A frozen timer shows up as count 0, a duplicated one
 * as a count far above the expected rate.
 *
 * Published at 0x860 (all LONG, big-endian):
 *   0x860 magic 0x54494D52 ("TIMR")   0x864 etv_timer calls
 *   0x868 VBL queue calls             0x86C etv handler address (TPA proof)
 *   0x870 old handler from Setexc     0x874 _hz_200 ticks elapsed
 *   0x878 run counter                 0x87C DONE 0x900D / 0xBAAD timeout
 *   0x880 second Setexc result (restore)
 */
typedef signed long int32_t;
typedef unsigned long uint32_t;
typedef unsigned short uint16_t;
typedef short int16_t;

static volatile uint32_t etv_calls, vbl_calls;

static uint32_t rd32(uint32_t a)
{
    uint32_t v;
    __asm__ __volatile__("move.l %1@,%0" : "=d"(v) : "a"((void *)a) : "memory");
    return v;
}
static void wr32(uint32_t a, uint32_t v)
{
    __asm__ __volatile__("move.l %1,%0@" : : "a"((void *)a), "d"(v) : "memory");
}
/* BIOS Setexc: arguments first (handler LONG, vec WORD), the function number
   last so it is on top of the stack - exactly like the GEMDOS helper in
   tosprobe.c.  Forgetting the function word made the trap read vec (0x100) as
   "fn" and answer EINVFN (-32), i.e. nothing was installed. */
static int32_t bios5(int16_t vec, uint32_t handler)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\t"
                         "move.w %2,-(%%sp)\n\t"
                         "move.w #5,-(%%sp)\n\t"
                         "trap #13\n\t"
                         "addq.l #8,%%sp"
                         : "=r"(r)
                         : "r"((int32_t)handler), "r"((int32_t)vec)
                         : "d1", "d2", "a0", "a1", "a2", "memory");
    return r;
}
static void gdos_puts(const char *s)
{
    register int32_t r __asm__("d0");
    __asm__ __volatile__("move.l %1,-(%%sp)\n\t"
                         "move.w #9,-(%%sp)\n\t"
                         "trap #1\n\t"
                         "addq.l #6,%%sp"
                         : "=r"(r) : "r"((int32_t)(uint32_t)s)
                         : "d1", "d2", "a0", "a1", "a2", "memory");
    (void)r;
}

static void etv_handler(void) { ++etv_calls; }
static void vbl_handler(void) { ++vbl_calls; }

/* The queue is an array of code pointers terminated by NULL. */
static void *vbl_queue[2] = { (void *)vbl_handler, (void *)0 };

#define HZ200 0x4BAu
#define VBLQUEUE 0x456u
#define VEC_ETV 0x100

int _tos_main(void)
{
    uint32_t t0, elapsed, guard = 0, n;
    int32_t old, restored;
    int timeout = 0;

    /* Fresh-run protocol: clear the result, bump the run counter, and only
       then start.  A stale PASS from an earlier run can never be read as this
       run's outcome. */
    wr32(0x860u, 0u);
    wr32(0x87Cu, 0u);
    n = rd32(0x878u);
    wr32(0x878u, (n == 0xFFFFFFFFu) ? 1u : n + 1u);
    wr32(0x864u, 0u);
    wr32(0x868u, 0u);
    wr32(0x874u, 0u);

    gdos_puts("TOSTICK: timer hooks\r\n");

    /* Both handlers live in this program's own text. */
    old = bios5(VEC_ETV, (uint32_t)(uint32_t)etv_handler);
    wr32(0x86Cu, (uint32_t)(uint32_t)etv_handler);
    wr32(0x870u, (uint32_t)old);
    wr32(VBLQUEUE, (uint32_t)(uint32_t)vbl_queue);

    /* 400 units of _hz_200 = 2 s at 200 Hz.  The guard turns "the clock never
       advances" into a reported timeout instead of a hang. */
    t0 = rd32(HZ200);
    while ((uint32_t)((rd32(HZ200)) - t0) < 400u) {
        if (++guard > 30000000u) { timeout = 1; break; }
    }
    elapsed = (uint32_t)(rd32(HZ200)) - t0;

    wr32(VBLQUEUE, 0u);
    restored = bios5(VEC_ETV, (uint32_t)old);
    wr32(0x880u, (uint32_t)restored);

    wr32(0x864u, etv_calls);
    wr32(0x868u, vbl_calls);
    wr32(0x874u, elapsed);
    wr32(0x860u, 0x54494D52u);            /* "TIMR": results are complete */
    wr32(0x87Cu, timeout ? 0xBAADu : 0x900Du);
    gdos_puts("TOSTICK: done\r\n");
    return timeout ? 1 : 0;
}
