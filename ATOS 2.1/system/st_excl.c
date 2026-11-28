/*
 * st_excl.c - exclusive ST mode: hand the whole machine to a plain EmuTOS
 * (RAM-TOS \SYSTEM\STTOS.IMG, built from port/emutos with -DATOS_EXCL) and
 * show the Shifter screen on the ET4000 through the mirror blob
 * (include/st_mirror.h, system/st_mirror*.{S,c}).
 *
 * Back to ATOS: ESC ESC (or Alt+F4) -> "EXIT TO ATOS? Y/N", or the program
 * ends.  With enough TT-RAM the trip is not one-way: launch saves the
 * kernel's context and copies ST-RAM and the RAM-TOS window to TT-RAM, the
 * blob's resume entry copies them back and returns from launch, and
 * st_excl_resume() sets the chips up again (no reboot).  Without the copy
 * it is a reset, as before.  Meant for games and demos that program the ST
 * chips themselves and can never run in a window.
 */
#include <stdint.h>
#include "st_mirror.h"
#include "kernel_fat.h"
#include "kernel_memory.h"
#include "vofa_et4000.h"
#include "tt_layout.h"

extern int kvideo_program_mode_format(uint16_t width, uint16_t height, uint8_t bpp);
extern uint8_t kvideo_dac_value6(uint8_t v);

uint32_t kernel_st_ram_bytes;
volatile uint32_t kdbg_excl_stage, kdbg_excl_err;
volatile uint32_t kdbg_excl_blob, kdbg_excl_state, kdbg_excl_vbr;
volatile uint32_t kdbg_excl_mirror_abi;     /* ABI of the last STMIRROR.BIN read */

/* everything allocated for one trip, freed when ATOS comes back */
static void *excl_allocs[24];
static unsigned excl_n;
static void *track(void *p)
{
    if (p && excl_n < sizeof excl_allocs / sizeof excl_allocs[0])
        excl_allocs[excl_n++] = p;
    return p;
}
static void excl_free_all(void)
{
    while (excl_n)
        (void)kmem_free(excl_allocs[--excl_n], KMEM_OWNER_KERNEL);
}

static void *tt_alloc(uint32_t bytes)
{
    uint8_t *p = (uint8_t *)track(kmem_alloc(bytes, 16u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1));
    /* Everything here must survive the RAM-TOS and the program it runs, which
       only know ST-RAM: refuse an ST-RAM fallback. */
    if (p && (uint32_t)(uintptr_t)p < 0x01000000u) {
        kmem_free(p, KMEM_OWNER_KERNEL);
        --excl_n;
        return 0;
    }
    if (p) {
        uint32_t i;
        for (i = 0; i < bytes; ++i)
            p[i] = 0;
    }
    return p;
}

static int32_t fail(uint32_t stage, int32_t err)
{
    kdbg_excl_stage = stage;
    kdbg_excl_err = (uint32_t)err;
    excl_free_all();
    return err;
}

uint32_t kdbg_excl_snap[4];

#ifndef ST_USER_PROT
#define ST_USER_PROT 1      /* STE mode: user-mode tree, ST supervisor protection */
#endif

/* what the chips looked like before the trip (kernel BSS: in the snapshot) */
static struct {
    uint16_t w, h; uint8_t bpp, have_dac;
    uint8_t shifter[0x62];                     /* 0xFF8200.. */
    uint8_t mfp[0x30];                         /* 0xFFFA00.. (odd bytes) */
    uint8_t *dac;                              /* 768 bytes, TT-RAM */
} excl_saved;

extern void kernel_wm_damage_all(void);
extern void kernel_wm_desktop_repaint(void);
extern void kblock_cache_clear(void);
extern int kernel_preemption_enable(void);
extern uint8_t kvideo_mode_bpp(void);
extern uint16_t kvideo_mode_width(void);
extern uint16_t kvideo_mode_height(void);

static void excl_save_chips(void)
{
    volatile uint8_t *io = (volatile uint8_t *)(uintptr_t)VOFA_IO;
    unsigned i;
    excl_saved.w = kvideo_mode_width(); excl_saved.h = kvideo_mode_height();
    excl_saved.bpp = kvideo_mode_bpp();
    /* only registers a Mega ST has (0xFF8261 and friends bus-error) */
    excl_saved.shifter[0x01] = *(volatile uint8_t *)0xFFFF8201u;
    excl_saved.shifter[0x03] = *(volatile uint8_t *)0xFFFF8203u;
    excl_saved.shifter[0x0a] = *(volatile uint8_t *)0xFFFF820Au;
    excl_saved.shifter[0x60] = *(volatile uint8_t *)0xFFFF8260u;
    for (i = 0x40u; i < 0x60u; ++i)
        excl_saved.shifter[i] = *(volatile uint8_t *)(uintptr_t)(0xFFFF8200u + i);
    for (i = 1; i < sizeof excl_saved.mfp; i += 2u)
        excl_saved.mfp[i] = *(volatile uint8_t *)(uintptr_t)(0xFFFFFA00u + i);
    excl_saved.have_dac = 0;
    if (excl_saved.dac) {
        io[0x3c7] = 0;
        for (i = 0; i < 768u; ++i)
            excl_saved.dac[i] = io[0x3c9];
        /* a RAMDAC that cannot be read back gives one value everywhere */
        for (i = 1; i < 768u; ++i)
            if (excl_saved.dac[i] != excl_saved.dac[0]) { excl_saved.have_dac = 1; break; }
    }
}

static void ikbd_send(uint8_t b)
{
    uint32_t n = 200000u;
    while (!(*(volatile uint8_t *)0xFFFFFC00u & 2u) && --n) ;
    *(volatile uint8_t *)0xFFFFFC02u = b;
}

/* ATOS030 card: read its ID register with the bus error vector pointed at a
   local exit, so a machine without the card (or Hatari without --atos030)
   just answers "no".  The kernel runs without the PMMU, at the VBR it set. */
/* The raw probe uses MOVEC VBR and a 32-bit address: 68020 and later only.
   The kernel also runs on a plain 68000 ST, where MOVEC is an illegal
   instruction (the boot ended in a kernel panic as soon as ksnd_boot()
   looked for the card) and 0xF0000018 would alias low RAM on the 24-bit
   bus.  card030_probe_id() below gates it on the CPU type. */
uint32_t card030_probe_raw(void);
__asm__(
    "    .text\n"
    "    .globl card030_probe_raw\n"
    "card030_probe_raw:\n"
    "    movem.l %d2/%a2-%a3,-(%sp)\n"
    "    move.w  %sr,%d2\n"
    "    ori.w   #0x0700,%sr\n"
    "    .long   0x4e7a9801\n"              /* movec vbr,a1 */
    "    move.l  8(%a1),%a2\n"
    "    lea     1f(%pc),%a0\n"
    "    move.l  %a0,8(%a1)\n"
    "    move.l  %sp,%a3\n"
    "    moveq   #-1,%d0\n"
    "    move.l  #0xF0000018,%a0\n"
    "    moveq   #0,%d1\n"
    "    move.b  (%a0),%d1\n"
    "    move.l  %d1,%d0\n"
    "    bra.s   2f\n"
    "1:  move.l  %a3,%sp\n"                /* bus error: drop the frame */
    "    moveq   #-1,%d0\n"
    "2:  move.l  %a2,8(%a1)\n"
    "    move.w  %d2,%sr\n"
    "    movem.l (%sp)+,%d2/%a2-%a3\n"
    "    rts\n");

uint32_t card030_probe_id(void)
{
    extern uint8_t kernel_cpu_type;            /* kernel_entry.S: 0 = 68000 ... 3 = 68030 */
    if (kernel_cpu_type < 2u)
        return 0xFFFFFFFFu;                    /* no 68030 card on a 68000/68010 */
    return card030_probe_raw();
}

/* Back from the trip: memory and CPU are as at launch; the chips are not. */
static int32_t st_excl_resume(void)
{
    volatile uint8_t *mfp = (volatile uint8_t *)0xFFFFFA00u;
    volatile uint8_t *io = (volatile uint8_t *)(uintptr_t)VOFA_IO;
    volatile uint8_t *p = (volatile uint8_t *)(uintptr_t)g_tt.params;
    unsigned i;
    uint16_t sr;
    __asm__ __volatile__("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) :: "memory");
    if (card030_probe_id() == CARD030_ID_VALUE)
        CARD030_REG(CARD030_NMI_CTL) = 0;       /* the kernel has its own VBL: no watchdog */
    p[0] = p[1] = p[2] = p[3] = 0;              /* no 'EXCL' for the next boot */
    /* Shifter: screen base, sync, resolution, palette */
    *(volatile uint8_t *)0xFFFF8201u = excl_saved.shifter[0x01];
    *(volatile uint8_t *)0xFFFF8203u = excl_saved.shifter[0x03];
    *(volatile uint8_t *)0xFFFF820Au = excl_saved.shifter[0x0a];
    *(volatile uint8_t *)0xFFFF8260u = excl_saved.shifter[0x60];
    for (i = 0x40u; i < 0x60u; ++i)
        *(volatile uint8_t *)(uintptr_t)(0xFFFF8200u + i) = excl_saved.shifter[i];
    /* YM: silent, all channels off */
    *(volatile uint8_t *)0xFFFF8800u = 7u; *(volatile uint8_t *)0xFFFF8802u = 0xffu;
    for (i = 8u; i < 11u; ++i) {
        *(volatile uint8_t *)0xFFFF8800u = (uint8_t)i; *(volatile uint8_t *)0xFFFF8802u = 0;
    }
    /* MFP: as before the trip; timer data registers read back counts, so
       Timer C (200 Hz) and D get their standard reloads */
    mfp[0x19] = mfp[0x1b] = mfp[0x1d] = 0;
    mfp[0x03] = excl_saved.mfp[0x03]; mfp[0x05] = excl_saved.mfp[0x05];
    mfp[0x17] = excl_saved.mfp[0x17];
    mfp[0x1f] = excl_saved.mfp[0x1f]; mfp[0x21] = excl_saved.mfp[0x21];
    mfp[0x23] = 192u; mfp[0x25] = excl_saved.mfp[0x25] ? excl_saved.mfp[0x25] : 2u;
    mfp[0x19] = excl_saved.mfp[0x19]; mfp[0x1b] = excl_saved.mfp[0x1b];
    mfp[0x1d] = excl_saved.mfp[0x1d];
    mfp[0x0b] = mfp[0x0d] = mfp[0x0f] = mfp[0x11] = 0;
    /* keyboard: ACIA and IKBD reset (relative mouse, joystick events) */
    *(volatile uint8_t *)0xFFFFFC00u = 3u;
    *(volatile uint8_t *)0xFFFFFC00u = 0x96u;
    ikbd_send(0x80u); ikbd_send(0x01u);
    (void)kernel_preemption_enable();           /* Timer C + ACIA vectors, ring */
    mfp[0x07] = excl_saved.mfp[0x07]; mfp[0x09] = excl_saved.mfp[0x09];
    mfp[0x13] = excl_saved.mfp[0x13]; mfp[0x15] = excl_saved.mfp[0x15];
    /* the card: the desktop's mode and RAMDAC */
    (void)kvideo_program_mode_format(excl_saved.w, excl_saved.h, excl_saved.bpp);
    if (excl_saved.have_dac) {
        io[0x3c8] = 0;
        for (i = 0; i < 768u; ++i)
            io[0x3c9] = excl_saved.dac[i];
    } else {
        extern void kgfx_palette_defaults(void);
        kgfx_palette_defaults();
    }
    /* the game may have written to the disk behind the kernel's cache */
    kblock_cache_clear();
    excl_free_all();
    excl_saved.dac = 0;
    kdbg_excl_stage = 20u;
    __asm__ __volatile__("move.w %0,%%sr" :: "d"(sr) : "memory");
    kernel_wm_damage_all();
    kernel_wm_desktop_repaint();
    return 0;
}

/* bootdrive: 0 = A:, 2 = C: ...; prg: optional program for the RAM-TOS to
   run instead of its desktop ("C:\\GAMES\\X\\X.PRG"); when it ends the
   RAM-TOS reboots into ATOS.  Returns only on failure (< 0). */
/* SLV (system/world.c): patches for the next start, facts of the last run */
static struct {
    uint8_t n, len[ST_SLV_MAX];
    uint32_t at[ST_SLV_MAX];
    uint8_t find[ST_SLV_MAX][ST_SLV_BYTES], rep[ST_SLV_MAX][ST_SLV_BYTES];
} slv_next;
st_excl_learned_t g_excl_learned;
static uint32_t slv_cacr;              /* SLV CACHE= for the next start */
void st_excl_slv_clear(void) { slv_next.n = 0; slv_cacr = 0; }
void st_excl_slv_cache(uint32_t cacr) { slv_cacr = cacr; }
int st_excl_slv_add(const uint8_t *find, const uint8_t *rep, unsigned len, uint32_t at)
{
    unsigned i;
    if (slv_next.n >= ST_SLV_MAX || len < 2u || len > ST_SLV_BYTES) return -1;
    slv_next.at[slv_next.n] = at;
    for (i = 0; i < len; ++i) { slv_next.find[slv_next.n][i] = find[i]; slv_next.rep[slv_next.n][i] = rep[i]; }
    slv_next.len[slv_next.n++] = (uint8_t)len;
    return 0;
}

int32_t st_excl_start(uint32_t bootdrive, const char *prg)
{
    const char *path = g_tt.sttos_img;   /* STTOS.IMG / STTOS16.IMG (TT layout) */
    uint32_t size = 0, got = 0, entry, beg, i, blob_size, mstack_top;
    uint8_t attr = 0, *img, *blob;
    st_mirror_state_t *m;
    uint32_t *vbr;
    uint8_t *tramp;
    typedef int (*launch_t)(const void *, void *, uint32_t, uint32_t, uint32_t);

    int ste = (bootdrive & 0x200u) != 0;      /* TOS.CFG MACHINE=STE */

    kdbg_excl_stage = 1u;
    if (!g_tt.profile)
        return fail(1u, -0x3e9);          /* < 16 MB TT-RAM: no exclusive mode (ATOS_ERR_NEEDS_TT) */
    if (!path)
        return fail(1u, -33);
    if (kfat_stat_path(path, &size, &attr) != FAT_FILE_FOUND || size < 0x400u || size > 0x80000u)
        return fail(1u, -33);
    img = (uint8_t *)tt_alloc(size + 16u);
    if (!img)
        return fail(2u, -39);
    if (kfat_load_path(path, img, size, &got) != FAT_FILE_FOUND || got != size)
        return fail(3u, -11);
    entry = ((uint32_t)img[4] << 24) | ((uint32_t)img[5] << 16) | ((uint32_t)img[6] << 8) | img[7];
    beg = ((uint32_t)img[8] << 24) | ((uint32_t)img[9] << 16) | ((uint32_t)img[10] << 8) | img[11];
    /* The RAM-TOS is linked into TT-RAM at 0x03800000 (port/emutos
       emutos.ld, ATOS_EXCL); older images sat in low ST-RAM. */
    if (img[0] != 0x60u || entry < beg || entry >= beg + size ||
        !((beg >= 0x800u && beg <= 0x10000u) || (beg >= g_tt.win_base && beg < g_tt.altram_hi)))
        return fail(4u, -66);

    /* the mirror: a separate file, loaded only now (include/st_mirror.h) */
    blob_size = 0;
    if (kfat_stat_path(ST_MIRROR_FILE, &blob_size, &attr) != FAT_FILE_FOUND ||
        blob_size < ST_MIRROR_HDR_BYTES || blob_size > 0x40000u)
        return fail(6u, -33);
    blob = (uint8_t *)tt_alloc(blob_size + 16u);
    if (!blob)
        return fail(5u, -39);
    if (kfat_load_path(ST_MIRROR_FILE, blob, blob_size, &got) != FAT_FILE_FOUND || got != blob_size)
        return fail(6u, -11);
    {
        uint32_t ssize = *(uint32_t *)(void *)(blob + ST_MIRROR_OFF_SSIZE);
        kdbg_excl_mirror_abi = *(uint32_t *)(void *)(blob + ST_MIRROR_OFF_ABI);
        if (*(uint32_t *)(void *)(blob + ST_MIRROR_OFF_MAGIC) != ST_MIRROR_MAGIC ||
            kdbg_excl_mirror_abi != ST_MIRROR_ABI ||
            ssize < sizeof(*m) || ssize > 0x100000u)
            return fail(6u, -66);               /* another kernel's mirror */
        m = (st_mirror_state_t *)tt_alloc(ssize);
    }
    vbr = (uint32_t *)tt_alloc(1024u + 256u * 6u + 16u);
    {
        uint8_t *stk = (uint8_t *)tt_alloc(ST_MIRROR_STACK + 16u);
        if (!blob || !m || !vbr || !stk)
            return fail(5u, -39);
        mstack_top = ((uint32_t)(uintptr_t)stk + ST_MIRROR_STACK) & ~15u;
    }

    /* mirror state */
    m->card = (volatile uint8_t *)(uintptr_t)VOFA_MEM;
    m->io = (volatile uint8_t *)(uintptr_t)VOFA_IO;
    m->res = 0xffu;
    m->every = 2u;                         /* 25 fps: leaves the game its main-loop time */
    m->ste = (uint8_t)ste;
    for (i = 0; i < 64u; ++i)
        m->dac[i] = kvideo_dac_value6((uint8_t)i);
    for (i = 0; i < 256u; ++i) {
        uint16_t d = 0;
        unsigned b;
        for (b = 0; b < 8u; ++b)
            if (i & (0x80u >> b))
                d |= (uint16_t)(0xc000u >> (2u * b));
        m->dbl[i] = d;
    }
    {   /* Hatari: the host can draw the mirror (NatFeat); then every frame */
        extern int ksnd_nf_probe(const char *name, uint32_t *id_out);
        extern uint32_t ksnd_available(void);
        extern uint32_t ksnd_transport_kind(void);
        uint32_t id = 0;
        if (ksnd_nf_probe("NF_ATOS_STMIR", &id) == 1 && id) {
            m->nf_mir = id;
            m->every = 1u;
            /* STE games change colours per raster band: with the host
               drawing, the card runs 640x480 in 256 colours */
            m->mode8 = (uint8_t)(ste ? 1u : 0u);
        }
        id = 0;
        if (ksnd_nf_probe("NF_ATOS_DMASND", &id) == 1 && id)
            m->nf_snd = id;             /* fallback: Hatari's own DMA sound mixer */
        id = 0;
        /* only when the kernel found the coprocessor and loaded its driver:
           the card's SPI link if that is the bound transport (the card page
           is mapped in this mode), else Hatari's NatFeats.  USB is not
           reachable here: the NetUSBee driver lives in the kernel. */
        if (ksnd_available() && ksnd_transport_kind() == 3u && card030_probe_id() == CARD030_ID_VALUE) {
            m->asnd_spi = 1u;
            m->asnd_id = 1u;            /* "on"; the transport is the card */
        } else if (ksnd_available() && ksnd_nf_probe("NF_ATOS_SOUND", &id) == 1 && id)
            m->asnd_id = id;            /* STE DMA sound -> ATOS Sound (ESP32 protocol) */
        m->mw_master = 40u; m->mw_left = 20u; m->mw_right = 20u;   /* LMC1992 0 dB */
    }
    /* the mirror's pace adapts between its start value and 2 steps slower */
    m->every_min = m->every;
    m->every_max = (uint8_t)(m->every + 2u);
    m->game_cacr = slv_cacr;
    slv_cacr = 0;
    m->params = (volatile uint8_t *)(uintptr_t)g_tt.params;
    *(uint32_t *)(void *)(blob + ST_MIRROR_OFF_PARAMS) = g_tt.params;
    {   unsigned k, b;
        m->slv_n = slv_next.n;
        for (k = 0; k < slv_next.n; ++k) {
            m->slv_len[k] = slv_next.len[k];
            m->slv_at[k] = slv_next.at[k];
            for (b = 0; b < ST_SLV_BYTES; ++b) { m->slv_find[k][b] = slv_next.find[k][b]; m->slv_rep[k][b] = slv_next.rep[k][b]; }
        }
        slv_next.n = 0;
        g_excl_learned.valid = 0;
    }
    m->magic = ST_MIRROR_MAGIC;
    *(st_mirror_state_t **)(void *)(blob + ST_MIRROR_OFF_STATE) = m;
    *(uint32_t *)(void *)(blob + ST_MIRROR_OFF_STACK) = mstack_top;

    /* VBR table: every vector forwards to page 0, except VBL and bus error. */
    tramp = (uint8_t *)(vbr + 256);
    for (i = 0; i < 256u; ++i) {
        uint8_t *t = tramp + i * 6u;
        t[0] = 0x2fu; t[1] = 0x38u;             /* move.l (n*4).w,-(sp) */
        t[2] = (uint8_t)((i * 4u) >> 8); t[3] = (uint8_t)(i * 4u);
        t[4] = 0x4eu; t[5] = 0x75u;             /* rts */
        vbr[i] = (uint32_t)(uintptr_t)t;
    }
    vbr[2] = (uint32_t)(uintptr_t)(blob + ST_MIRROR_OFF_BUSERR);
    vbr[28] = (uint32_t)(uintptr_t)(blob + ST_MIRROR_OFF_VBL);
    vbr[0x46] = (uint32_t)(uintptr_t)(blob + ST_MIRROR_OFF_ACIA);   /* MFP 6: IKBD ACIA */
    /* ATOS030 card: its watchdog NMI (level 7, autovector 31) brings the
       keyboard back to a program that masks every interrupt (ESC ESC). The
       blob switches the watchdog on at the first VBL. */
    m->card030 = (uint8_t)(card030_probe_id() == CARD030_ID_VALUE);
    if (m->card030)
        vbr[31] = (uint32_t)(uintptr_t)(blob + ST_MIRROR_OFF_NMI);
    if (ste) {
        vbr[0x48] = (uint32_t)(uintptr_t)(blob + ST_MIRROR_OFF_TIMERB);   /* MFP 8: Timer B */
        vbr[0x45] = (uint32_t)(uintptr_t)(blob + ST_MIRROR_OFF_TIMERC);   /* MFP 5: Timer C */
        vbr[9] = (uint32_t)(uintptr_t)(blob + ST_MIRROR_OFF_TRACE);       /* trace: trapped pages */
    }
    kdbg_excl_blob = (uint32_t)(uintptr_t)blob;
    kdbg_excl_state = (uint32_t)(uintptr_t)m;
    kdbg_excl_vbr = (uint32_t)(uintptr_t)vbr;

    /* parameters for the RAM-TOS: magic + boot drive */
    {
        volatile uint8_t *p = (volatile uint8_t *)(uintptr_t)g_tt.params;
        p[0] = 'E'; p[1] = 'X'; p[2] = 'C'; p[3] = 'L';
        p[4] = 0; p[5] = 0; p[6] = (uint8_t)((bootdrive & 0x100u) ? 'D' : 0); p[7] = (uint8_t)(bootdrive & 0xffu);
        /* where everything is, for a debugger after the kernel is gone */
        ((volatile uint32_t *)(void *)p)[2] = (uint32_t)(uintptr_t)m;
        ((volatile uint32_t *)(void *)p)[3] = (uint32_t)(uintptr_t)vbr;
        ((volatile uint32_t *)(void *)p)[4] = (uint32_t)(uintptr_t)blob;
        {   /* +0x80: program path (up to 119 characters) */
            volatile char *d = (volatile char *)(p + 0x80);
            uint32_t k = 0;
            if (prg)
                for (; prg[k] && k < 119u; ++k)
                    d[k] = (char)((prg[k] >= 'a' && prg[k] <= 'z') ? prg[k] - 32 : prg[k]);
            d[k] = 0;
            m->hold_on = (uint8_t)(k != 0u);  /* a program: hide EmuTOS's boot */
            p[5] = 0;
        }
        /* +0x18: top of ST-RAM for the RAM-TOS's phystop (see launch) */
        ((volatile uint32_t *)(void *)p)[6] = kernel_st_ram_bytes ? kernel_st_ram_bytes : 0x400000u;
    }

    /* PMMU tree (68030, TC = E | PS 32K | TIA 8 | TIB 9):
         level A, 16 MB per entry: 0 -> level B table, the TT-RAM blocks
         identity, every other block mirrors the 24-bit ST space - so a
         program written for the 68000 that stores to $0FFF8240 (an absolute
         long with junk in the top byte, harmless with 24 address lines)
         reaches the palette instead of a bus error (Rick Dangerous does);
         level B, 32 KB pages of the ST space: identity, except the empty ROM
         area 0xFC0000-0xFEFFFF, which reads as zeros (a TOS 1.x ROM lives
         there on an ST and some programs checksum it).  The RAM-TOS keeps
         this tree (port/emutos startup.S, ATOS_EXCL). */
    {
        uint32_t *la = (uint32_t *)tt_alloc(256u * 4u + 16u);
        uint32_t *lb = (uint32_t *)tt_alloc(512u * 4u + 16u);
        uint32_t *la_u = 0, *lb_u = 0, *lc_u = 0;  /* user-mode tree (ST_USER_PROT) */
        uint32_t *lc = (uint32_t *)track(kmem_alloc(128u * 4u, 256u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1));
        /* STE: RAM pages standing in for 0xFF8200, 0xFF8900, 0xFF9200 */
        uint8_t *shp = (uint8_t *)track(kmem_alloc(0x300u, 256u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1));
        if (ste && shp) {
            volatile uint8_t *hw = (volatile uint8_t *)0xFFFF8200u;
            for (i = 0; i < 0x300u; ++i)
                shp[i] = 0;
            for (i = 0x200u; i < 0x300u; ++i)
                shp[i] = 0xffu;                 /* joypads: nothing pressed */
            for (i = 0; i <= STE_DMA_LAST; ++i)
                if (ste_dma_void(i))
                    shp[0x100u + i] = 0xffu;    /* DMA sound: void STE bytes read 0xFF */
            shp[0x01] = hw[0x01]; shp[0x03] = hw[0x03]; shp[0x0a] = hw[0x0a]; shp[0x60] = hw[0x60];
            for (i = 0x40u; i < 0x60u; ++i)
                shp[i] = hw[i];
            m->vpage = shp;
            m->dpage = shp + 0x100u;
            m->hw_sync = shp[0x0a]; m->hw_res = shp[0x60]; m->hw_hi = shp[0x01]; m->hw_mid = shp[0x03];
        } else if (ste)
            ste = 0, m->ste = 0;
        uint8_t *zp = (uint8_t *)track(kmem_alloc(0x8000u, 0x8000u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1));
        /* STE ROM area 0xE00000: a read-only copy of the TOS image, as a
           program reading "the ROM" (font, header, tables) finds on an STE;
           the rest of 0xE00000-0xEFFFFF reads as zeros.  It passed through to
           the empty bus before (Electro: bus error at 0xE7B388).  32 KB
           aligned: one level-B descriptor per 32 KB. */
        uint8_t *rom = (uint8_t *)track(kmem_alloc(0x40000u, 0x8000u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1));
        volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)g_tt.params;
        extern volatile uint32_t g_world_tt_bytes;
        uint32_t tt_blocks = g_world_tt_bytes >> 24;
        if (rom && (uint32_t)(uintptr_t)rom >= 0x01000000u) {
            for (i = 0; i < 0x40000u; ++i)
                rom[i] = i < size ? img[i] : 0u;
        } else
            rom = 0;
        if (la && lb && lc && zp && (uint32_t)(uintptr_t)zp >= 0x01000000u &&
            (uint32_t)(uintptr_t)lc >= 0x01000000u) {
            for (i = 0; i < 0x8000u; ++i)
                zp[i] = 0;
            if (tt_blocks == 0u || tt_blocks > 15u)
                tt_blocks = 4u;
            for (i = 0; i < 256u; ++i) {
                if (i == 0u)
                    la[i] = (uint32_t)(uintptr_t)lb | 2u;
                else if (i <= tt_blocks)
                    la[i] = (i << 24) | 1u;
                else if (i == 0xF0u && m->card030)
                    la[i] = 0xF0000000u | 0x41u;            /* ATOS030 card registers, CI */
                else if (ste && i != 0x80u)
                    la[i] = (uint32_t)(uintptr_t)lb | 2u;   /* 24-bit mirror through the same pages */
                else
                    la[i] = 0x00000041u;        /* mirror of block 0, cache inhibit (0x80: blob I/O alias) */
            }
            for (i = 0; i < 512u; ++i) {
                uint32_t a = i << 15;
                if (a >= 0x00fc0000u && a < 0x00ff0000u)
                    lb[i] = (uint32_t)(uintptr_t)zp | 0x45u;   /* zeros, read-only, CI */
                else if (a >= 0x00e00000u && a < 0x00e40000u && rom)
                    lb[i] = ((uint32_t)(uintptr_t)rom + (a - 0x00e00000u)) | 0x05u;  /* TOS image, read-only */
                else if (a >= 0x00e00000u && a < 0x00f00000u)
                    lb[i] = (uint32_t)(uintptr_t)zp | 0x45u;   /* rest of the ROM area: zeros */
                else if (a >= 0x00c00000u)
                    lb[i] = a | 0x41u;                         /* card, ROM, I/O: CI */
                else
                    lb[i] = a | 1u;
            }
            if (ste) {
                /* STE: the last 32 KB block (0xFF8000, the I/O area) gets
                   256-byte pages; the STE-only pages are invalid and fault
                   into the blob (mirror_io), the rest maps straight through.
                   TC: PS 256 B, TIA 8, TIB 9, TIC 7; levels A/B terminate
                   early everywhere else. */
                for (i = 0; i < 128u; ++i) {
                    uint32_t a = 0x00ff8000u + (i << 8);
                    if (a == STE_PAGE_VIDEO) {
                        m->lc_valid[0] = (uint32_t)(uintptr_t)shp | 1u;
                        m->lc_slot[0] = (uint8_t)i;
                        /* not trapped: a MOVEM to the palette that faults
                           sends Hatari's 68030 MMU into an endless rerun, and
                           the palette page is the busiest one (the video
                           counter stays the last VBL's value) */
                        lc[i] = m->lc_valid[0];
                    } else if (a == STE_PAGE_DMA) {
                        m->lc_valid[1] = (uint32_t)(uintptr_t)(shp + 0x100u) | 1u;
                        m->lc_slot[1] = (uint8_t)i;
                        lc[i] = 0u;             /* trapped: microwire shift */
                    }
                    else if (a == STE_PAGE_JOY)
                        lc[i] = (uint32_t)(uintptr_t)(shp + 0x200u) | 1u;
                    else
                        lc[i] = a | 0x41u;
                }
                lb[511] = (uint32_t)(uintptr_t)lc | 2u;
                m->lc = lc;
                m->trap_on = 1u;
                /* User-mode tree (CRP, TC.SRE; the tree above is the SRP's):
                   as on an ST, a user-mode access to 0-0x7FF or to the I/O
                   area 0xFF8000-0xFFFFFF is a bus error (GLUE).  Without it a
                   routine a game runs again in user mode silently read the
                   vectors and wrote the registers (Jungle: then RTS to 0).
                   Fetches stay transparent (TT0), the rest is the same map. */
                if (ST_USER_PROT) {
                    la_u = (uint32_t *)tt_alloc(256u * 4u + 16u);
                    lb_u = (uint32_t *)tt_alloc(512u * 4u + 16u);
                    lc_u = (uint32_t *)track(kmem_alloc(128u * 4u, 256u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1));
                    if (la_u && lb_u && lc_u && (uint32_t)(uintptr_t)lc_u >= 0x01000000u) {
                        for (i = 0; i < 128u; ++i)
                            lc_u[i] = i < 8u ? 0u : ((i << 8) | 1u);
                        for (i = 0; i < 512u; ++i)
                            lb_u[i] = lb[i];
                        lb_u[0] = (uint32_t)(uintptr_t)lc_u | 2u;
                        lb_u[511] = 0u;
                        for (i = 0; i < 256u; ++i) {
                            if (la[i] == ((uint32_t)(uintptr_t)lb | 2u))
                                la_u[i] = (uint32_t)(uintptr_t)lb_u | 2u;
                            else if (i == 0xF0u && m->card030)
                                la_u[i] = 0u;           /* card registers */
                            else
                                la_u[i] = la[i];
                        }
                        m->user_prot = 1u;
                    } else
                        la_u = 0;
                }
            }
            p[16] = 0x7fff0002u;                    /* +0x40 CRP: limit 7FFF, short table */
            p[17] = (uint32_t)(uintptr_t)(la_u ? la_u : la);   /* +0x44 */
            p[18] = ste ? 0x80808970u : 0x80f08900u;   /* +0x48 TC */
            /* +0xF8 SRP (after the program path at +0x80): the supervisor
               tree when the user tree is in CRP; TC.SRE selects it */
            p[62] = 0x7fff0002u;
            p[63] = (uint32_t)(uintptr_t)la;
            if (la_u)
                p[18] |= 0x02000000u;               /* TC.SRE */
            /* +0x4C TT0: blocks 0-3, program space (FC 2 and 6), any R/W.
               FC base 010, mask 100 (bits 6-4, 2-0).  It was 0x00038107
               (base 000, mask 111: every FC), which let the DATA accesses of
               block 0 bypass the PMMU too: an STE register written as an
               absolute long ($00FF8240, $00FF8924) reached the Mega ST
               chips instead of the RAM pages (wrong STE palette, bus error
               on the microwire). */
            p[19] = ste ? 0x00038124u : 0u;
        } else {
            p[16] = p[17] = p[18] = p[19] = 0;
        }
    }

    /* exit without a reboot: snapshot of ST-RAM and the RAM-TOS window.
       kdbg_excl_snap: bit0 resume block, bit1 ST copy from the heap, bit2 ST
       copy in the TPA, bit3 window copy, bit4 accepted; [1] = window bytes,
       [2] = ST bytes, [3] = largest free heap block when it was tried. */
    {
        extern uint32_t kmem_user_largest(int tt);
        st_resume_t *rb = (st_resume_t *)tt_alloc(sizeof(st_resume_t));
        uint32_t st_top = kernel_st_ram_bytes ? kernel_st_ram_bytes : 0x400000u;
        uint32_t st_len = (st_top - 8u) & ~15u, tt_len = (size + 0x100000u + 15u) & ~15u;
        uint8_t *b1 = 0;
        /* The TOS personality TPA (4 MB) is idle when no TOS program runs:
           put the ST-RAM copy there FIRST and keep the kernel heap for the
           RAM-TOS window copy.  With 16 MB TT-RAM the heap cannot hold both;
           taking the heap for the ST copy whenever it happened to have 4 MB
           free left ~1.1 MB for the window, so Y rebooted instead of resuming. */
        {
            extern int tos_tpa_free(void) __attribute__((weak));
            if (rb && g_tt.tpa_lo && g_tt.tpa_hi - g_tt.tpa_lo >= st_len && (!tos_tpa_free || tos_tpa_free()))
                b1 = (uint8_t *)(uintptr_t)g_tt.tpa_lo;
        }
        if (rb && !b1)
            b1 = (uint8_t *)track(kmem_alloc(st_len, 16u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1));
        kdbg_excl_snap[0] = (rb ? 1u : 0u) | ((b1 && (uint32_t)(uintptr_t)b1 != g_tt.tpa_lo) ? 2u : 0u) |
                            ((b1 && (uint32_t)(uintptr_t)b1 == g_tt.tpa_lo) ? 4u : 0u);
        kdbg_excl_snap[1] = tt_len; kdbg_excl_snap[2] = st_len; kdbg_excl_snap[3] = kmem_user_largest(1);
        uint8_t *b2 = b1 ? (uint8_t *)track(kmem_alloc(tt_len, 16u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1)) : 0;
        if (b2) kdbg_excl_snap[0] |= 8u;
        excl_saved.dac = (uint8_t *)track(kmem_alloc(768u, 16u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1));
        if (rb && b1 && b2 && (uint32_t)(uintptr_t)b1 >= 0x01000000u && (uint32_t)(uintptr_t)b2 >= 0x01000000u &&
            !((uint32_t)(uintptr_t)b2 < beg + tt_len && (uint32_t)(uintptr_t)b2 + tt_len > beg) &&
            !((uint32_t)(uintptr_t)b1 < beg + tt_len && (uint32_t)(uintptr_t)b1 + st_len > beg)) {
            rb->nreg = 2u;
            rb->reg[0][0] = (uint32_t)(uintptr_t)b1; rb->reg[0][1] = 8u;  rb->reg[0][2] = st_len;
            rb->reg[1][0] = (uint32_t)(uintptr_t)b2; rb->reg[1][1] = beg; rb->reg[1][2] = tt_len;
            rb->magic = ST_RESUME_MAGIC;
            kdbg_excl_snap[0] |= 16u;
            *(st_resume_t **)(void *)(blob + ST_MIRROR_OFF_RBLK) = rb;
        }
        /* the kernel BSS is in ST-RAM, which the game overwrites: keep a copy
           of the snapshot diagnostics in the params block (TT-RAM), +0x60 */
        {volatile uint32_t *d = (volatile uint32_t *)(uintptr_t)(g_tt.params + 0x60u);unsigned k;
         for (k = 0; k < 4u; ++k) d[k] = kdbg_excl_snap[k];}
        if ((uint32_t)(uintptr_t)excl_saved.dac < 0x01000000u)
            excl_saved.dac = 0;
        excl_save_chips();
    }

    /* the card: 640x480, 16 colours planar (256 colours chunky in mode8); black */
    {
        int r = kvideo_program_mode_format(640u, 480u, m->mode8 ? 8u : 4u);
        if (r < 0)
            return fail(7u, r);
        vofa_et4000_vram_fill((uintptr_t)VOFA_MEM,
                              (m->mode8 ? ST_MIRROR_PITCH8 : ST_MIRROR_PITCH) * ST_MIRROR_H, 0u);
    }

    /* Mono monitor (MFP GPIP7 low): put the Shifter in high resolution, as
       the ROM would, so the RAM-TOS reads back a consistent mode (a Shifter
       left in low resolution next to a mono monitor stalls its boot). */
    if (!(*(volatile uint8_t *)0xFFFFFA01u & 0x80u))
        *(volatile uint8_t *)0xFFFF8260u = 2u;

    {   /* nothing the mirror needs may lie where the RAM-TOS is copied */
        uint32_t lo = beg, hi = beg + size + 0x100000u;   /* + its BSS */
        uint32_t objs[4];
        unsigned k;
        objs[0] = (uint32_t)(uintptr_t)blob; objs[1] = (uint32_t)(uintptr_t)m;
        objs[2] = (uint32_t)(uintptr_t)vbr;  objs[3] = (uint32_t)(uintptr_t)img;
        for (k = 0; k < 4u; ++k)
            if (objs[k] >= lo && objs[k] < hi)
                return fail(10u, -39);
    }

    kdbg_excl_stage = 8u;
    if (((launch_t)(void *)(blob + ST_MIRROR_OFF_LAUNCH))(img, (void *)(uintptr_t)beg, size, entry,
                                                         (uint32_t)(uintptr_t)vbr) == 1) {
        /* what the run showed, before st_excl_resume frees the state */
        g_excl_learned.valid = 1u;
        g_excl_learned.ste = m->ste;
        g_excl_learned.frames = m->prog_frames;
        g_excl_learned.dma_vbls = m->dma_vbls;
        g_excl_learned.mw_reads = m->mw_reads;
        g_excl_learned.dma_traps = m->trap_n[1];
        g_excl_learned.asnd_sent = m->asnd_sent;
        g_excl_learned.slv_hits = m->slv_hits;
        g_excl_learned.every_last = m->every;
        g_excl_learned.every_up = m->every_up;
        g_excl_learned.cacr = m->game_cacr;
        g_excl_learned.quit = m->quit_req || m->kb_dialogs;   /* ended by ESC ESC / Alt+F4 */
        {   unsigned k;
            g_excl_learned.slv_n = m->slv_n;
            for (k = 0; k < ST_SLV_MAX; ++k) g_excl_learned.slv_at[k] = m->slv_at[k];
        }
        return st_excl_resume();                /* the program ended or ESC ESC -> Y */
    }
    return fail(9u, -1);                        /* not reached */
}
