/* ATOSRUN.PRG - launcher agent of the windowed TOS world.
 *
 * Started by the world's AES (EMUDESK.INF #Z 01) instead of the GEM desktop.
 * It is a GEM application itself (appl_init): GEM programs it Pexec's then
 * run as children of a GEM shell, the way TOS desktops start them - from a
 * character-mode parent their appl_init failed and they quit at once.  It waits for run requests that ATOS posts in a mailbox in the
 * world's TT window (0x03F00600, see system/world.c) and executes each one
 * with Pexec from drive H:, which the host has just pointed at the folder of
 * the program the user double-clicked on the ATOS desktop.  Waiting is Vsync()
 * - the world then sleeps until its next tick.
 */
typedef unsigned long uint32_t;
typedef signed long int32_t;
typedef unsigned short uint16_t;

typedef struct {
    volatile uint32_t magic;        /* 'RUN!' */
    volatile uint32_t seq;          /* bumped by ATOS for every request */
    volatile uint32_t done;         /* = seq when the program has finished */
    volatile int32_t rc;            /* Pexec result */
    volatile uint32_t agent;        /* agent heartbeat (set once alive) */
    uint32_t pad[3];
    char path[128];                 /* "H:\\NAME.PRG" */
    char tail[128];                 /* command line, Pascal string */
} mailbox_t;

/* Host table + 0x600: 0x03F00600 with 64 MB TT-RAM (TF536), 0x01BE0600 with
   16 MB (PAK68/3 + FRAK) - ATOS include/tt_layout.h.  The world's alt-RAM top
   ($5A4 ramtop, set from the host table) says which layout runs. */
static uint32_t ramtop_value;
static int32_t read_ramtop(void)
{
    uint32_t v;
    __asm__ __volatile__("move.l 0x5a4.w,%0" : "=d"(v));
    ramtop_value = v;
    return 0;
}
static mailbox_t *find_mailbox(void)
{
    __asm__ __volatile__("move.l %0,-(%%sp)\n\tmove.w #38,-(%%sp)\n\ttrap #14\n\taddq.l #6,%%sp"
                         :: "r"(read_ramtop) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
    if (ramtop_value > 0x01000000UL && ramtop_value <= 0x02000000UL)
        return (mailbox_t *)0x01BE0600UL;
    return (mailbox_t *)0x03F00600UL;
}
#define MAILBOX (find_mailbox())

static void vsync(void)
{
    __asm__ __volatile__("move.w #37,-(%%sp)\n\ttrap #14\n\taddq.l #2,%%sp"
                         ::: "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}
static void cconws(const char *s)
{
    __asm__ __volatile__("move.l %0,-(%%sp)\n\tmove.w #9,-(%%sp)\n\ttrap #1\n\taddq.l #6,%%sp"
                         :: "r"(s) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}
static void dsetdrv(uint16_t d)
{
    __asm__ __volatile__("move.w %0,-(%%sp)\n\tmove.w #14,-(%%sp)\n\ttrap #1\n\taddq.l #4,%%sp"
                         :: "r"((int32_t)d) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}
static void dsetpath(const char *p)
{
    __asm__ __volatile__("move.l %0,-(%%sp)\n\tmove.w #59,-(%%sp)\n\ttrap #1\n\taddq.l #6,%%sp"
                         :: "r"(p) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}

static short control[5], global[15], intin[16], intout[16];
static void *addrin[4], *addrout[2];
static void *aespb[6] = { control, global, intin, intout, addrin, addrout };
static void aes(short op, short ni, short no, short ai)
{
    control[0] = op; control[1] = ni; control[2] = no; control[3] = ai; control[4] = 0;
    __asm__ __volatile__("move.l %0,%%d1\n\tmove.w #200,%%d0\n\ttrap #2"
                         :: "r"(aespb) : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}

static int is_gem_name(const char *p)
{
    const char *e = p;
    while (*p) { if (*p == '.') e = p; ++p; }
    /* .TOS/.TTP are character-mode programs, everything else is GEM */
    return !((e[1] == 'T' && e[2] == 'O' && e[3] == 'S') || (e[1] == 'T' && e[2] == 'T' && e[3] == 'P'));
}

/*
 * One request per life: the agent hands the program to the AES with
 * shel_write() and quits; the AES runs it like the TOS desktop would and then
 * starts the agent again (gemshlib.c, MACHINE_ATOS_WINDOW), which reports the
 * end of the program and waits for the next double-click.
 */
void _tos_main(void)
{
    mailbox_t *mb = MAILBOX;

    aes(10, 0, 1, 0);                   /* appl_init */
    if (mb->magic == 0x52554E21UL && mb->pad[0] == mb->seq && mb->done != mb->seq)
        mb->done = mb->seq;             /* the program we launched has ended */
    cconws("\033E\033f");               /* clear, cursor off */
    intin[0] = 256; aes(78, 1, 1, 1);   /* graf_mouse(M_OFF) while idle */
    mb->agent = 0x52554E21UL;           /* 'RUN!': the agent is listening */
    while (mb->magic != 0x52554E21UL || mb->seq == mb->done)
        vsync();
    mb->pad[0] = mb->seq;               /* launched */
    dsetdrv(7);                         /* H: = the program's folder; shel_write */
    dsetpath("\\");                     /* saves this as the program's directory */
    intin[0] = 1; intin[1] = (short)is_gem_name(mb->path); intin[2] = 0;
    addrin[0] = mb->path; addrin[1] = mb->tail;
    aes(121, 3, 1, 2);                  /* shel_write(SHW_EXEC, isgem, 0, cmd, tail) */
    intin[0] = 257; aes(78, 1, 1, 1);   /* M_ON for the program */
    aes(19, 0, 1, 0);                   /* appl_exit */
}
