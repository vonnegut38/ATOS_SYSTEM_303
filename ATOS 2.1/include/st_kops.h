/*
 * st_kops.h - what the kernel gives the ST subsystem (\SYSTEM\STMIRROR.BIN).
 *
 * The subsystem (system/st_setup.c + the mirror, system/st_mirror*.{S,c}) is
 * a position-independent file loaded only when a program starts in the
 * exclusive ST/STE mode.  It reaches the kernel only through this table, so
 * the two can be built and updated apart.
 *
 * Compatibility: ST_KOPS_VERSION counts incompatible changes of this table
 * (it is ST_MIRROR_ABI in the module header).  New members go at the END and
 * raise nothing: the module reads `size` and treats members past it as
 * missing (NULL).
 */
#ifndef ST_KOPS_H
#define ST_KOPS_H
#include <stdint.h>
#include "st_mirror.h"
#include "tt_layout.h"
#include "kernel_fat.h"

/* SLV patches for the next start (filled by system/world.c in the kernel) */
typedef struct {
    uint8_t n, len[ST_SLV_MAX];
    uint32_t at[ST_SLV_MAX];
    uint8_t find[ST_SLV_MAX][ST_SLV_BYTES], rep[ST_SLV_MAX][ST_SLV_BYTES];
    uint32_t cacr;                         /* SLV CACHE= for the next start */
} st_slv_next_t;

typedef struct st_kops {
    uint32_t version;                      /* ST_KOPS_VERSION */
    uint32_t size;                         /* sizeof(st_kops_t) of the kernel */
    /* memory and files */
    void *(*kmem_alloc)(uint32_t bytes, uint32_t align, uint16_t owner, uint16_t flags, int prefer_tt);
    int (*kmem_free)(void *p, uint16_t owner);
    uint32_t (*kmem_user_largest)(int tt);
    enum fat_file_state (*kfat_stat_path)(const char *path, uint32_t *size, uint8_t *attr);
    enum fat_file_state (*kfat_load_path)(const char *path, void *dst, uint32_t max, uint32_t *got);
    void (*kblock_cache_clear)(void);
    int (*tos_tpa_free)(void);             /* may be NULL */
    /* video */
    int (*kvideo_program_mode_format)(uint16_t w, uint16_t h, uint8_t bpp);
    uint8_t (*kvideo_dac_value6)(uint8_t v);
    uint8_t (*kvideo_mode_bpp)(void);
    uint16_t (*kvideo_mode_width)(void);
    uint16_t (*kvideo_mode_height)(void);
    void (*kgfx_palette_defaults)(void);
    void (*kernel_wm_damage_all)(void);
    void (*kernel_wm_desktop_repaint)(void);
    /* interrupts, sound, card */
    int (*kernel_preemption_enable)(void);
    int (*ksnd_nf_probe)(const char *name, uint32_t *id_out);
    uint32_t (*ksnd_available)(void);
    uint32_t (*ksnd_transport_kind)(void);
    uint32_t (*card030_probe_id)(void);
    /* kernel data */
    tt_layout_t *tt;                       /* g_tt */
    volatile uint32_t *world_tt_bytes;     /* g_world_tt_bytes */
    uint32_t *st_ram_bytes;                /* kernel_st_ram_bytes */
    st_slv_next_t *slv;                    /* in: patches for this start */
    st_excl_learned_t *learned;            /* out: what the run showed */
    /* diagnostics for a debugger (kernel BSS) */
    volatile uint32_t *dbg_stage, *dbg_err, *dbg_blob, *dbg_state, *dbg_vbr;
    uint32_t *dbg_snap;                    /* [4] */
} st_kops_t;

#define ST_KOPS_VERSION ST_MIRROR_ABI

/* module entry (STMIRROR.BIN + ST_MIRROR_OFF_SETUP): self = where the kernel
   loaded the file.  Returns < 0 on failure, 0 after a trip that came back. */
typedef int32_t (*st_setup_t)(const st_kops_t *k, uint8_t *self, uint32_t self_bytes,
                              uint32_t bootdrive, const char *prg);
#endif
