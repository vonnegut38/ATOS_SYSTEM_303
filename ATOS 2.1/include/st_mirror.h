/*
 * st_mirror.h - ATOS exclusive ST mode: the resident Shifter -> ET4000 mirror.
 *
 * In the exclusive ST mode ATOS hands the whole machine to a plain EmuTOS
 * (RAM-TOS, \SYSTEM\STTOS.IMG) so games and demos can own every chip, as on a
 * real ST.  Nobody watches the Shifter's own output (no colour monitor), so a
 * small position-independent blob in TT-RAM - which an ST program never
 * touches - shows the Shifter screen on the VOFA/ET4000 card:
 *
 *   - the VBR points at a 256-entry table built by ATOS.  Every entry is a
 *     trampoline "move.l (n*4).w,-(sp); rts", so the vectors the OS and the
 *     game write into page 0 keep working exactly as with VBR = 0;
 *   - the VBL entry (vector 28) first runs mirror_frame(): it reads the
 *     Shifter base, resolution and palette and copies the 16-pixel groups that
 *     changed since the last frame to the card (640x480, 16 colours, planar
 *     layout of kgfx_planar4.h), doubling ST low resolution to 640x400;
 *   - the bus error entry (vector 2) completes READS from the empty ROM area
 *     0xFC0000-0xFEFFFF with zeros (a TOS 1.x ROM lives there on an ST; some
 *     games checksum it) and forwards everything else to the page-0 handler.
 *
 * Layout of the blob (st_mirror_entry.S):
 *   +0  bra launch        (src, dst, bytes, entry, vbr) - never returns
 *   +4  bra vbl_entry
 *   +8  bra buserr_entry
 *   +12 bra acia_entry    (keyboard: Alt+F4 asks "end the game?")
 *   +16 struct st_mirror_state *  (filled by ATOS)
 *   +20 'MIRR'
 *   +24 bra timerb_entry  (STE: split screens, MFP vector 0x120)
 *   +28 top of the mirror's stack in TT-RAM (filled by ATOS)
 *   +32 bra resume_entry  (back to ATOS without a reboot)
 *   +36 st_resume_t *     (filled by ATOS)
 *   +40 parameters        (filled by ATOS: g_tt.params)
 *   +44 bra timerc_entry  (STE: microwire shift, MFP vector 0x114)
 *   +48 bra trace_entry   (STE: end of a trapped register access, vector 9)
 *   +52 bra nmi_entry     (ATOS030 card: level-7 watchdog NMI, vector 31)
 *
 * Shared by the blob (-m68020 -mpcrel) and the kernel: fixed-size fields only.
 */
#ifndef ATOS_ST_MIRROR_H
#define ATOS_ST_MIRROR_H
#include <stdint.h>

#define ST_MIRROR_MAGIC     0x4d495252u    /* 'MIRR' */
#define ST_MIRROR_OFF_LAUNCH 0u
#define ST_MIRROR_OFF_VBL    4u
#define ST_MIRROR_OFF_BUSERR 8u
#define ST_MIRROR_OFF_ACIA   12u          /* IKBD ACIA interrupt (MFP vector 0x118) */
#define ST_MIRROR_OFF_STATE  16u
#define ST_MIRROR_OFF_MAGIC  20u
#define ST_MIRROR_OFF_TIMERB 24u          /* MFP Timer B (vector 0x120): STE split screens */
#define ST_MIRROR_OFF_STACK  28u          /* top of the mirror's own stack (TT-RAM), filled by ATOS */
#define ST_MIRROR_STACK      0x2000u
#define ST_MIRROR_OFF_RESUME 32u          /* bra resume_entry: back to ATOS without a reboot */
#define ST_MIRROR_OFF_RBLK   36u          /* st_resume_t *, filled by ATOS (0 = no resume) */
#define ST_MIRROR_OFF_PARAMS 40u          /* exclusive-mode parameters (g_tt.params), filled by ATOS */
#define ST_MIRROR_OFF_TIMERC 44u          /* MFP Timer C (vector 0x114), STE: microwire shift */
#define ST_MIRROR_OFF_TRACE  48u          /* trace (vector 9): re-arm a trapped STE page */
#define ST_MIRROR_OFF_NMI    52u          /* level 7 (vector 31): ATOS030 card watchdog */
/* The mirror is a file, \SYSTEM\STMIRROR.BIN, loaded only when a program
   starts in the exclusive mode.  ABI: the entry offsets above and the
   kernel-visible part of st_mirror_state_t; bump it when either changes.
   New state fields appended at the end need no bump: the kernel allocates
   the state size the mirror reports. */
#define ST_MIRROR_ABI        2u           /* 2: setup in the module, kernel table st_kops_t */
#define ST_MIRROR_OFF_ABI    56u          /* .long ST_MIRROR_ABI */
#define ST_MIRROR_OFF_SSIZE  60u          /* .long sizeof(st_mirror_state_t) of the mirror */
#define ST_MIRROR_OFF_SETUP  64u          /* bra.w st_setup (include/st_kops.h) */
#define ST_MIRROR_HDR_BYTES  68u
#define ST_MIRROR_FILE       "\\SYSTEM\\STMIRROR.BIN"
/* ATOS030 card registers (doc/KARTA-030-ATOS-ZGODNOSC.md; the card project's
   KAMIENIE_MILOWE.md): byte registers on a 4-byte stride, supervisor data */
#define CARD030_BASE        0xF0000000u
#define CARD030_ID          0x18u          /* reads 0xA3 */
#define CARD030_ID_VALUE    0xA3u
#define CARD030_NMI_CTL     0x20u          /* bit 0: watchdog on */
#define CARD030_NMI_PER     0x24u          /* period in frames */
#define CARD030_NMI_ACK     0x28u          /* cause, read clears */
#define CARD030_NMI_KICK    0x30u          /* write: count again from the period */
#define CARD030_SPI_DATA    0x34u          /* write: shift a byte out; read: byte shifted in */
#define CARD030_SPI_CTL     0x38u          /* write bit0: /CS; read: 1 CS, 2 busy, 4 READY, 8 PRESENT */
#define CARD030_SPI_DIV     0x3Cu          /* SCK = clk / (2 * (DIV + 1)) */
#define CARD030_SPI_BUSY    0x02u
#define CARD030_SPI_READY   0x04u
#define CARD030_SPI_PRESENT 0x08u
#define CARD030_REG(o)      (*(volatile uint8_t *)(uintptr_t)(CARD030_BASE + (o)))
#define ST_RESUME_MAGIC      0x5253554du   /* 'RSUM' */
#define ST_SLV_MAX           8u            /* code patches per program (SLV) */
#define ST_ASND_PCM          12288u        /* PCM of one ATOS Sound chunk (3 VBLs at 50 kHz stereo) */
#define ST_ASND_VBLS         3u            /* VBLs per chunk */
#define ST_SLV_BYTES         16u           /* bytes per pattern */
/* Facts of the last exclusive run, for a learned SLV (kernel side) */
/* Compatibility log (docs/SRODOWISKO-TOS-STE-ANALIZA.md, stage 2): what a
   program did that the environment does not do like an STE.  Read by the
   host harness (work/compat.py) through params+8 -> state. */
#define ST_LOG_MAGIC  0x414c4f47u          /* 'ALOG' */

/* STE DMA sound page (0xFF8900) as the STE decodes it (Hatari ioMemTabSTE,
   measured on hardware): the even halves of the address registers and
   0x14-0x1F, 0x26-0x3F are "void" - writes are ignored, reads give 0xFF;
   0x40 and up is a bus error.  A RAM page that returned what was written
   made programs probing for a Falcon (0xFF8930-0xFF8943: crossbar, codec)
   take their Falcon path: Jungle jumped to 0. */
#define STE_DMA_LAST  0x3fu
static inline int ste_dma_void(unsigned r)
{
    return (r >= 0x02u && r <= 0x12u && !(r & 1u)) || (r >= 0x14u && r <= 0x1fu) ||
           (r >= 0x26u && r <= STE_DMA_LAST);
}
#define ST_LOG_BE     16u
typedef struct {
    uint32_t addr, pc;                     /* fault address, PC of the access */
    uint16_t ssw, n;                       /* special status word, times seen */
} st_be_log_t;

typedef struct {
    uint32_t valid, ste, frames, dma_vbls, mw_reads, dma_traps, asnd_sent, slv_hits, quit;
    uint32_t every_last, every_up, cacr;   /* mirror pace at the end, slowdowns, CACR used */
    uint32_t slv_n, slv_at[ST_SLV_MAX];    /* where each patch was found */
} st_excl_learned_t;

/* Exit without a reboot: launch saves the kernel's CPU context and copies
   the memory the game and the RAM-TOS may overwrite (ST-RAM, the RAM-TOS
   window in TT-RAM) to TT-RAM buffers; resume copies it back, restores the
   context and returns from launch (d0 = 1).  Fixed layout: asm uses it. */
typedef struct st_resume {
    uint32_t magic;                        /* +0  'RSUM' = snapshot wanted */
    uint32_t regs[11];                     /* +4  d2-d7 a2-a6 */
    uint32_t sp;                           /* +48 at launch's return address */
    uint32_t sr;                           /* +52 */
    uint32_t vbr, cacr, tc;                /* +56 +60 +64 */
    uint32_t crp[2];                       /* +68 */
    uint32_t tt0, tt1;                     /* +76 +80 */
    uint32_t resumed;                      /* +84 set by resume */
    uint32_t nreg;                         /* +88 regions (max 3) */
    uint32_t reg[3][3];                    /* +92 save buffer, source, bytes (multiple of 16) */
    uint32_t taken;                        /* +128 snapshot done */
    uint32_t usp;                          /* +132 user stack (the caller's process) */
} st_resume_t;

/* Direct path to the I/O registers for the blob: block 0x80 of the PMMU
   tree is an untranslated mirror of the 24-bit space, so these addresses
   never hit the pages the STE mode traps. */
#define ST_IO_ALIAS(a)      (0x80000000u | ((uint32_t)(a) & 0x00ffffffu))

/* STE mode: these 256-byte I/O pages are mapped to RAM pages ("shadow"
   registers) by the PMMU; the blob keeps them in step with the hardware */
#define STE_PAGE_VIDEO      0x00ff8200u    /* Shifter: 820D 820F 8265, 4096-colour palette */
#define STE_PAGE_DMA        0x00ff8900u    /* DMA sound + microwire (sound goes nowhere) */
#define STE_PAGE_JOY        0x00ff9200u    /* enhanced joystick ports */

/* Exclusive-mode parameters for the RAM-TOS (port/emutos, -DATOS_EXCL):
   host table + 0x8000 of the TT layout (include/tt_layout.h, g_tt.params);
   the blob gets the address from ATOS (header +40, state->params). */
#define ST_EXCL_MAGIC       0x4558434cu    /* 'EXCL' */

#define ST_MIRROR_W         640u
#define ST_MIRROR_H         480u
#define ST_MIRROR_PITCH     320u           /* 4 bytes per 8 pixels */
#define ST_MIRROR_TOP       40u            /* 400 visible lines, centred */
/* 256-colour card mode (Hatari, STE mode): 640x480x8 chunky, and the
   palette is noted per raster band (Timer B handlers that change colours) */
#define ST_MIRROR_PITCH8    640u
#define ST_MB_MAX           48u            /* palette bands per frame */

/* STE split screen: a Timer B handler that writes the video counter
   ($FF8205-09) mid-frame starts a second picture (a status panel) below
   that line, with its own line width, fine scroll and palette. */
typedef struct st_split {
    uint32_t addr;                         /* video counter written by the program */
    uint16_t line;                         /* first ST line of the second picture */
    uint8_t  lw, hs, hs4, valid, pad[2];   /* 820F, 8265, 8264 after the handler */
    uint16_t pal[16];                      /* palette of the second picture */
    uint16_t tpal[16];                     /* palette above the split */
} st_split_t;

typedef struct st_mirror_state {
    uint32_t magic;
    volatile uint8_t *card;                /* VOFA_MEM */
    volatile uint8_t *io;                  /* VOFA_IO (VGA ports at +0x3c0) */
    uint32_t frames;                       /* VBLs seen */
    uint32_t mirrored;                     /* frames actually compared */
    uint32_t groups;                       /* 16-pixel groups written */
    uint32_t base;                         /* screen base of the last frame */
    uint16_t pal[16];                      /* palette on the card */
    uint8_t  res;                          /* resolution on the card, 0xff = none */
    uint8_t  valid;                        /* shadow matches the card */
    uint8_t  every;                        /* mirror every n-th VBL (1 = all) */
    uint8_t  phase;
    uint8_t  dac[64];                      /* 6-bit gun -> value for this RAMDAC */
    uint16_t dbl[256];                     /* byte -> 16 bits, every bit doubled */
    /* bus error diagnostics */
    uint32_t be_count, be_done, be_addr, be_pc, be_ssw, be_fmt, be_op;
    /* Alt+F4: keyboard bytes seen after the program's ACIA handler */
    uint32_t kb_bytes, kb_dialogs;
    uint8_t  kb_alt, kb_skip, quit_req, kb_pad;
    /* STE mode (TOS.CFG MACHINE=STE): the emulated STE registers */
    uint8_t  ste;                          /* 1 = STE registers emulated */
    uint8_t  ste_res;                      /* resolution last mirrored */
    uint8_t  ste_pad[2];
    volatile uint8_t *vpage;               /* RAM page seen at 0xFF8200 (Shifter, STE) */
    volatile uint8_t *dpage;               /* RAM page seen at 0xFF8900 (DMA sound) */
    uint32_t dma_cur;                      /* DMA sound position (no sound is made) */
    uint32_t dma_on;                       /* DMA was running at the last VBL */
    uint8_t  hw_sync, hw_res, hw_hi, hw_mid;   /* last values given to the real Shifter */
    uint16_t spal[16];                     /* STE palette on the card */
    /* Timer B hook (STE split screens) */
    uint32_t tb_calls, tb_splits;          /* diagnostics */
    uint32_t tb_cnt;                       /* real video counter before the program's handler */
    uint32_t hw_base_prev;                 /* real screen base one frame earlier */
    uint8_t  tb_vc[3], tb_done;            /* RAM counter bytes before the handler; split seen */
    uint32_t act_age;                      /* frames since act was last seen */
    uint32_t cost_ticks;                   /* 200 Hz ticks spent mirroring (diagnostics) */
    uint32_t hz_first;                     /* 200 Hz counter at the first frame */
    uint32_t t_n, t_sync, t_pal, t_top, t_low;  /* fine time (26 us units) per stage, diagnostics */
    uint32_t b_st, b_tt, b_loop, b_io, b_done;  /* one-shot micro benchmark (26 us units) */
    uint32_t busy;                         /* the mirror is drawing (a nested VBL only syncs) */
    /* Hatari only: NF_ATOS_STMIR draws low resolution lines on the host
       (0 = not there, the blob's own loops draw) */
    uint32_t nf_mir;
    uint32_t nfp[8];                       /* source stride hscroll y0 lines card pitch top */
    uint8_t  nfmap[16];                    /* colour map */
    uint32_t flips, last_base;             /* screen address changes seen at VBL (program fps) */
    uint32_t cflips, last_cnt, vbl_n;      /* video counter written by the program's VBL: changes, VBLs */
    uint32_t hold;                         /* frames shown as "Starting ..." (EmuTOS hidden) */
    uint8_t  hold_on, hold_drawn, hold_started, hold_pad;
    uint32_t hold_sig, hold_after;         /* screen at the program's start; frames since */
    /* Hatari: NF_ATOS_DMASND plays the emulated STE DMA sound (0 = silent) */
    uint32_t nf_snd;
    uint32_t nfs[8];                       /* source bytes rate flags master left right */
    uint32_t dma_acc;                      /* rate remainder per VBL */
    uint8_t  mw_master, mw_left, mw_right, mw_busy;  /* LMC1992 (microwire); busy: mask rotated */
    uint32_t snd_calls, snd_bytes;         /* diagnostics */
    uint16_t tb_pal[16];                   /* palette before the handler */
    st_split_t sp;                         /* split of the frame being displayed */
    st_split_t act;                        /* split of the last full frame (mirrored) */
    uint8_t  shadow[32000];                /* ST screen as shown on the card */
    /* 256-colour mode (mode8): card 640x480x8; every STE colour gets its own
       card index (c_idx, kept across frames), every raster band its map */
    uint8_t  mode8, c_flush, b_n, ab_n;
    uint32_t c_used;                       /* card indices in use (0 = black) */
    uint32_t ab_age, b_over;
    uint16_t b_line[ST_MB_MAX];            /* bands of the frame being displayed */
    uint16_t b_pal[ST_MB_MAX][16];
    uint16_t ab_line[ST_MB_MAX];           /* bands of the last full frame */
    uint16_t ab_pal[ST_MB_MAX][16];
    uint16_t c_idx[4096];                  /* STE colour -> card index, 0 = none */
    uint8_t  lband[200];                   /* ST line -> band */
    uint8_t  bmap[ST_MB_MAX * 16u];        /* band, ST colour -> card index */
    uint32_t nfq[12];                      /* NatFeat block for the 8 bpp calls */
    uint32_t esc_frame;                    /* ESC ESC: frame of the first ESC */
    volatile uint8_t *params;              /* exclusive-mode parameters (TT layout) */
    uint8_t  esc_seen, esc_pad[3];
    /* STE registers with side effects: the DMA page is invalid in the
       PMMU; an access faults into the blob, which updates the shadow page
       (microwire shift), maps the page for that one instruction (rerun,
       trace bit) and invalidates it again in the trace exception - so code
       polling the microwire with every interrupt off still sees it move.
       idx 0 = 0xFF8200 (prepared, kept mapped: see st_excl.c), 1 = 0xFF8900. */
    volatile uint32_t *lc;                 /* PMMU level C (256-byte pages of 0xFF8000) */
    uint32_t lc_valid[2];                  /* descriptor that maps the shadow page */
    uint8_t  lc_slot[2];                   /* index of the page in lc */
    uint8_t  trap_on, trap_pend;           /* trap_pend = idx + 1 while mapped */
    uint8_t  card030, nmi_rx, nmi_last, nmi_on;  /* card present; ACIA byte seen at the last NMI; last byte read; watchdog set up */
    uint8_t  nmi_busy, nmi_pad[3];         /* inside mirror_nmi: a nested NMI only acknowledges */
    uint32_t nmi_n, nmi_keys;              /* NMIs taken, keyboard bytes read in them */
    uint32_t trap_n[2];                    /* diagnostics: accesses seen */
    /* STE DMA sound -> ATOS Sound (ASND v1, the ESP32 sound coprocessor):
       every VBL the bytes the DMA played become one PCM sample, scheduled
       right after the previous one on the device's render clock.  Transport:
       NF_ATOS_SOUND in Hatari (asnd_id); on the real machine the coprocessor
       link plugs in at asnd_exchange() in st_mirror.c. */
    uint32_t asnd_id;                      /* NF_ATOS_SOUND (0 = no ATOS Sound) */
    uint32_t asnd_session, asnd_seq, asnd_rate;   /* asnd_rate: device output rate */
    uint32_t asnd_t_lo, asnd_t_hi, asnd_t_rem;    /* next start frame on the device */
    uint32_t asnd_ring[8];                 /* samples still loaded (unloaded later) */
    uint8_t  asnd_state, asnd_ri, asnd_pad[2];    /* state: 0 new, 1 ready, 2 failed */
    uint32_t asnd_frames, asnd_src_rate, asnd_ch; /* the chunk being collected */
    uint32_t asnd_sent, asnd_err, asnd_late;      /* diagnostics */
    uint32_t asnd_crc[4][256];             /* CRC-32 slicing by 4, tables byte-swapped (st_mirror.c) */
    uint32_t asnd_x2n[32];                 /* x^(2^n) mod p: CRC combine */
    uint16_t asnd_gl[256], asnd_gr[256];   /* signed 8 -> S16 LE (byte-swapped) with gain */
    uint32_t asnd_gkey, asnd_vbls;         /* gain the tables hold; VBLs in the chunk */
    uint32_t asnd_pre, asnd_pre_crc;       /* next packet ends with this many PCM bytes of known CRC */
    uint8_t  asnd_req[32u + 4096u];
    uint8_t  asnd_rep[256];
    uint8_t  asnd_pcm[ST_ASND_PCM] __attribute__((aligned(4)));
    /* SLV (program.SLV next to the program, see system/world.c): code
       patches, applied once the program has unpacked itself - at its first
       access to a trapped STE page or 2 s after it started - by a search of
       ST-RAM; plus what was learned for a first-run SLV. */
    uint8_t  slv_n, slv_done, slv_len[ST_SLV_MAX], slv_mask;   /* mask: patches applied */
    uint8_t  slv_find[ST_SLV_MAX][ST_SLV_BYTES], slv_rep[ST_SLV_MAX][ST_SLV_BYTES];
    uint32_t slv_hits;                     /* patches applied (all places) */
    uint32_t slv_at[ST_SLV_MAX];           /* in: known address (0 = search); out: first hit */
    uint32_t prog_frames;                  /* VBLs since the program started */
    uint32_t mw_reads, dma_vbls;           /* learned: microwire polls, VBLs with DMA on */
    /* speed: SLV CACHE= (caches for the program once it has unpacked) and
       the mirror's own pace (every n-th VBL, adjusted to what drawing costs) */
    uint32_t game_cacr;                    /* 0 = caches stay off (default) */
    uint8_t  cacr_set, every_min, every_max, every_pad;   /* pad: cheap windows in a row */
    uint32_t cost_acc, cost_n;             /* fine time (26 us) of the last mirrored frames */
    uint32_t every_up, every_down;         /* diagnostics: pace changes */
    /* ATOS Sound transport in the exclusive mode: 0 = NatFeats (asnd_id is
       the NF id), 1 = the ATOS030 card's SPI link (asnd_id is only "on") */
    uint8_t  asnd_spi, asnd_spi_pad[3];
    /* STE DMA sound end-of-frame -> MFP Timer A event input (TACR = 8):
       counted here, the program's Timer A handler called like the MFP would */
    uint32_t ta_ev, ta_fired;
    uint16_t ta_cnt, ta_pad;
    uint32_t asnd_xlen, asnd_xp;           /* CRC combine: x^(8 len) mod p for the last len */
    uint8_t  vc_mine[3], vc_pad;           /* video counter bytes the mirror last put in vpage */
    uint8_t  dlg_on, dlg_pad[3];           /* "EXIT TO ATOS?" is up (VBL or NMI path) */
    uint32_t log_magic;                    /* ST_LOG_MAGIC once the log below is valid */
    uint32_t log_be_lost;                  /* distinct faults past ST_LOG_BE */
    st_be_log_t be_log[ST_LOG_BE];         /* bus errors: distinct (address, PC) */
    uint16_t dma_rd[256], dma_wr[256];     /* trapped 0xFF89xx accesses per register byte */
    uint32_t dma_bad_addr, dma_bad_pc, dma_bad_n;   /* last access past the STE registers (bus error) */
    uint16_t dma_bad_ssw, dma_bad_pad;
    uint32_t trap_lost;                    /* trapped-page traces that never came (recovered) */
    uint32_t trap_lost_pc;                 /* PC of the access that found one */
    uint8_t  trap_reg, trap_reg_pad[3];    /* register byte of the trapped access (DMA page) */
    /* ST supervisor protection: a separate PMMU tree for user mode (TC.SRE)
       with 0-0x7FF and the I/O area 0xFF8000-0xFFFFFF invalid, as the GLUE
       answers a user-mode access there with a bus error. */
    uint8_t  user_prot, user_prot_pad[3];
    uint32_t user_be_n;                    /* user-mode bus errors passed to the program */
    uint32_t user_be_addr, user_be_pc;     /* the last one */
} st_mirror_state_t;

#endif
