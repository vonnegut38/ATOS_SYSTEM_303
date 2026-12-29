/*
 * st_excl.c - the kernel's side of the exclusive ST/STE mode.
 *
 * The mode itself (RAM-TOS hand-over, PMMU trees, the mirror that shows the
 * Shifter screen on the ET4000, sound, the trip back) is the ST subsystem
 * module \SYSTEM\STMIRROR.BIN (system/st_setup.c + system/st_mirror*),
 * loaded only when a program starts in this mode.  The kernel keeps: the
 * loader, the table of kernel services it hands over (include/st_kops.h),
 * the ATOS030 card probe, the SLV patches world.c prepares and what the last
 * run showed.  The module can be updated without a new KERNEL.SYS as long as
 * ST_MIRROR_ABI (= ST_KOPS_VERSION) stays.
 */
#include <stdint.h>
#include "st_mirror.h"
#include "st_kops.h"
#include "kernel_fat.h"
#include "kernel_memory.h"
#include "kernel_block.h"
#include "kernel_video.h"
#include "kernel_graphics.h"
#include "kernel_sound_nf.h"
#include "kernel_wm.h"
#include "tt_layout.h"

extern uint8_t kvideo_dac_value6(uint8_t v);
extern int kernel_preemption_enable(void);
extern int ksnd_nf_probe(const char *name, uint32_t *id_out);
extern int tos_tpa_free(void) __attribute__((weak));
extern volatile uint32_t g_world_tt_bytes;
extern void kernel_wm_desktop_repaint(void);

uint32_t kernel_st_ram_bytes;
volatile uint32_t kdbg_excl_stage, kdbg_excl_err;
volatile uint32_t kdbg_excl_blob, kdbg_excl_state, kdbg_excl_vbr;
volatile uint32_t kdbg_excl_mirror_abi;     /* ABI of the last STMIRROR.BIN read */
uint32_t kdbg_excl_snap[4];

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

extern uint8_t kernel_cpu_type;                /* kernel_entry.S: 0 = 68000 ... 4 = 68040 */
uint32_t card030_probe_id(void)
{
    extern uint8_t kernel_cpu_type;            /* kernel_entry.S: 0 = 68000 ... 3 = 68030 */
    if (kernel_cpu_type < 2u)
        return 0xFFFFFFFFu;                    /* no 68030 card on a 68000/68010 */
    return card030_probe_raw();
}

/* SLV (system/world.c): patches for the next start, facts of the last run */
static st_slv_next_t slv_next;
st_excl_learned_t g_excl_learned;
void st_excl_slv_clear(void) { slv_next.n = 0; slv_next.cacr = 0; }
void st_excl_slv_cache(uint32_t cacr) { slv_next.cacr = cacr; }
int st_excl_slv_add(const uint8_t *find, const uint8_t *rep, unsigned len, uint32_t at)
{
    unsigned i;
    if (slv_next.n >= ST_SLV_MAX || len < 2u || len > ST_SLV_BYTES) return -1;
    slv_next.at[slv_next.n] = at;
    for (i = 0; i < len; ++i) { slv_next.find[slv_next.n][i] = find[i]; slv_next.rep[slv_next.n][i] = rep[i]; }
    slv_next.len[slv_next.n++] = (uint8_t)len;
    return 0;
}

/* bootdrive: 0 = A:, 2 = C: ...; bit 8 debug stop, bit 9 STE; prg: optional
   program for the RAM-TOS ("C:\\GAMES\\X\\X.PRG").  Returns < 0 on failure
   (-33: no STMIRROR.BIN, -66: a module for another kernel), 0 after a trip
   that came back without a reboot. */
int32_t st_excl_start(uint32_t bootdrive, const char *prg)
{
    {extern void kmmu_leave(void);kmmu_leave();}
    static st_kops_t ops;
    uint32_t size = 0, got = 0;
    uint8_t attr = 0, *mod;
    int32_t rc;

    kdbg_excl_stage = 1u;
    /* The mirror (st_mirror_entry.S) saves and maps through the 68030 PMMU
       (PMOVE TC/CRP/TT0).  A 68040 has no PMOVE: refuse here - the TOS world
       then falls back to its window - instead of the line-F PANIC. */
    if (kernel_cpu_type != 3u) {
        kdbg_excl_stage = 6u; kdbg_excl_err = (uint32_t)-0x3ea;
        return -0x3ea;                       /* ATOS_ERR_NEEDS_030 */
    }
    if (!g_tt.profile)
        return -0x3e9;                       /* < 16 MB TT-RAM (ATOS_ERR_NEEDS_TT) */
    if (kfat_stat_path(ST_MIRROR_FILE, &size, &attr) != FAT_FILE_FOUND ||
        size < ST_MIRROR_HDR_BYTES || size > 0x40000u) {
        kdbg_excl_stage = 6u; kdbg_excl_err = (uint32_t)-33;
        return -33;
    }
    /* TT-RAM only: the module must outlive the RAM-TOS and the program */
    mod = (uint8_t *)kmem_alloc(size + 16u, 16u, KMEM_OWNER_KERNEL, KMEM_READ | KMEM_WRITE, 1);
    if (!mod)
        return -39;
    if ((uint32_t)(uintptr_t)mod < 0x01000000u) {
        (void)kmem_free(mod, KMEM_OWNER_KERNEL);
        return -39;
    }
    if (kfat_load_path(ST_MIRROR_FILE, mod, size, &got) != FAT_FILE_FOUND || got != size) {
        (void)kmem_free(mod, KMEM_OWNER_KERNEL);
        return -11;
    }
    kdbg_excl_mirror_abi = *(uint32_t *)(void *)(mod + ST_MIRROR_OFF_ABI);
    if (*(uint32_t *)(void *)(mod + ST_MIRROR_OFF_MAGIC) != ST_MIRROR_MAGIC ||
        kdbg_excl_mirror_abi != ST_MIRROR_ABI) {
        (void)kmem_free(mod, KMEM_OWNER_KERNEL);
        kdbg_excl_stage = 6u; kdbg_excl_err = (uint32_t)-66;
        return -66;
    }
    ops.version = ST_KOPS_VERSION;
    ops.size = sizeof ops;
    ops.kmem_alloc = kmem_alloc;
    ops.kmem_free = kmem_free;
    ops.kmem_user_largest = kmem_user_largest;
    ops.kfat_stat_path = kfat_stat_path;
    ops.kfat_load_path = kfat_load_path;
    ops.kblock_cache_clear = kblock_cache_clear;
    ops.tos_tpa_free = tos_tpa_free;         /* weak: NULL without the TOS personality */
    ops.kvideo_program_mode_format = kvideo_program_mode_format;
    ops.kvideo_dac_value6 = kvideo_dac_value6;
    ops.kvideo_mode_bpp = kvideo_mode_bpp;
    ops.kvideo_mode_width = kvideo_mode_width;
    ops.kvideo_mode_height = kvideo_mode_height;
    ops.kgfx_palette_defaults = kgfx_palette_defaults;
    ops.kernel_wm_damage_all = kernel_wm_damage_all;
    ops.kernel_wm_desktop_repaint = kernel_wm_desktop_repaint;
    ops.kernel_preemption_enable = kernel_preemption_enable;
    ops.ksnd_nf_probe = ksnd_nf_probe;
    ops.ksnd_available = ksnd_available;
    ops.ksnd_transport_kind = ksnd_transport_kind;
    ops.card030_probe_id = card030_probe_id;
    ops.tt = &g_tt;
    ops.world_tt_bytes = &g_world_tt_bytes;
    ops.st_ram_bytes = &kernel_st_ram_bytes;
    ops.slv = &slv_next;
    ops.learned = &g_excl_learned;
    ops.dbg_stage = &kdbg_excl_stage; ops.dbg_err = &kdbg_excl_err;
    ops.dbg_blob = &kdbg_excl_blob; ops.dbg_state = &kdbg_excl_state; ops.dbg_vbr = &kdbg_excl_vbr;
    ops.dbg_snap = kdbg_excl_snap;
    if (kernel_cpu_type >= 4u)                         /* 040/060: push + invalidate */
        __asm__ __volatile__(".word 0xf4f8" ::: "memory");   /* cpusha bc */
    else
        __asm__ __volatile__(".long 0x4e7a0002\n\t"      /* movec cacr,d0 */
                             "or.l #0x0808,%%d0\n\t"     /* fresh code: clear both caches */
                             ".long 0x4e7b0002" ::: "d0", "memory");
    rc = ((st_setup_t)(void *)(mod + ST_MIRROR_OFF_SETUP))(&ops, mod, size, bootdrive, prg);
    (void)kmem_free(mod, KMEM_OWNER_KERNEL);
    return rc;
}
