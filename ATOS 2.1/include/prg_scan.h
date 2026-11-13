/* Launch profile of a TOS program from its code alone (no TOS.CFG next to
 * it): "click and it runs".  A GEM program (AES/VDI calls) goes to the TOS
 * window; anything else - games and demos that take the machine - goes to
 * the exclusive ST mode, as an STE when the code touches STE registers or
 * when nothing can be told (packed code: the STE is the superset), as an ST
 * when it touches only ST chips (an STE-mode quirk - the video counter is the
 * last VBL's value - must not break ST code that reads it).  A .TOS/.TTP
 * with no supervisor call and no hardware access is a text tool: the window
 * shows its output.
 *
 * The scan looks at the 16-bit words of TEXT+DATA:
 *   GEM:   move.w/l #200,d0 (AES) or #115,d0 (VDI) and trap #2
 *   super: move.w #$26,-(sp)/trap #14 (Supexec), #$20/trap #1 (Super)
 *   hw:    an absolute short/long address of a Shifter/MFP/YM/FDC register
 *   ste:   the same for DMA sound, blitter, joypads, fine scroll
 * Header-only: the kernel (system/world.c) and the host test share it. */
#ifndef ATOS_PRG_SCAN_H
#define ATOS_PRG_SCAN_H
#include <stdint.h>

typedef struct {
    uint32_t trap2, aes, vdi, hw, ste, super_calls, words;
    uint16_t w[3];          /* the last three words: patterns cross chunks */
    uint8_t have;           /* how many of w[] are valid (0..3) */
    uint8_t odd;            /* an odd byte carried to the next chunk */
    uint8_t odd_byte, pad;
} prg_scan_t;

enum { PRG_PROFILE_WINDOW = 0, PRG_PROFILE_ST = 1, PRG_PROFILE_STE = 2 };

static inline int prg_scan_hw_reg(uint16_t a)
{
    if (a >= 0x8240u && a < 0x8260u) return 1;                 /* palette */
    switch (a) {
    case 0x8201u: case 0x8203u: case 0x8205u: case 0x8207u: case 0x8209u:
    case 0x820au: case 0x8260u: case 0x8800u: case 0x8802u:
    case 0x8604u: case 0x8606u: case 0x8609u: case 0x860bu: case 0x860du:
    case 0xfc00u: case 0xfc02u:
        return 1;
    }
    return a >= 0xfa01u && a <= 0xfa2fu && (a & 1u);           /* MFP */
}
static inline int prg_scan_ste_reg(uint16_t a)
{
    if (a >= 0x8900u && a < 0x8940u) return 1;                 /* DMA sound, microwire */
    if (a >= 0x8a00u && a < 0x8a3eu) return 1;                 /* blitter */
    return a == 0x9200u || a == 0x9202u || a == 0x8264u || a == 0x8265u ||
           a == 0x820du || a == 0x820fu || a == 0x8e21u;
}
/* Extension words of a MOVE's source operand (the destination's absolute
   short then follows them). */
static inline unsigned prg_scan_src_ext(uint16_t op)
{
    unsigned mode = (op >> 3) & 7u, reg = op & 7u;
    if (mode == 5u || mode == 6u) return 1u;
    if (mode != 7u) return 0u;
    if (reg == 0u || reg == 2u || reg == 3u) return 1u;
    if (reg == 1u) return 2u;
    if (reg == 4u) return (op & 0xf000u) == 0x2000u ? 2u : 1u;   /* #imm: .l = 2 words */
    return 0u;
}
static inline int prg_scan_move_absw_dst(uint16_t op, unsigned dist)
{
    return (op & 0xc000u) == 0 && (op & 0x3000u) && (op & 0x0fc0u) == 0x01c0u &&
           prg_scan_src_ext(op) + 1u == dist;
}
static inline void prg_scan_init(prg_scan_t *s)
{
    uint8_t *p = (uint8_t *)s; unsigned i;
    for (i = 0; i < sizeof *s; ++i) p[i] = 0;
}
static inline void prg_scan_word(prg_scan_t *s, uint16_t x)
{
    uint16_t a = s->have >= 1 ? s->w[2] : 0, b = s->have >= 2 ? s->w[1] : 0,
             c = s->have >= 3 ? s->w[0] : 0;           /* a = previous, b, c older */
    ++s->words;
    if (x == 0x4e42u) ++s->trap2;
    /* move.w #n,d0..d2 / moveq: the immediate is this word, the opcode before */
    if (s->have >= 1 && (a == 0x303cu || a == 0x323cu || a == 0x343cu)) {
        if (x == 0x00c8u) ++s->aes;
        if (x == 0x0073u) ++s->vdi;
    }
    if (s->have >= 2 && b == 0x203cu && a == 0) {              /* move.l #n,d0 */
        if (x == 0x00c8u) ++s->aes;
        if (x == 0x0073u) ++s->vdi;
    }
    if (s->have >= 2 && b == 0x3f3cu &&
        ((a == 0x0026u && x == 0x4e4eu) || (a == 0x0020u && x == 0x4e41u)))
        ++s->super_calls;
    if (s->have >= 1 && (a == 0xffffu || a == 0x00ffu)) {      /* absolute long */
        if (prg_scan_hw_reg(x)) ++s->hw;
        if (prg_scan_ste_reg(x)) ++s->ste;
    }
    if ((s->have >= 1 && ((a & 0x3fu) == 0x38u || prg_scan_move_absw_dst(a, 1u))) ||
        (s->have >= 2 && prg_scan_move_absw_dst(b, 2u)) ||
        (s->have >= 3 && prg_scan_move_absw_dst(c, 3u))) {     /* absolute short */
        if (prg_scan_hw_reg(x)) ++s->hw;
        if (prg_scan_ste_reg(x)) ++s->ste;
    }
    s->w[0] = s->w[1]; s->w[1] = s->w[2]; s->w[2] = x;
    if (s->have < 3) ++s->have;
}
static inline void prg_scan_feed(prg_scan_t *s, const uint8_t *p, uint32_t n)
{
    uint32_t i = 0;
    if (s->odd && n) { prg_scan_word(s, (uint16_t)((s->odd_byte << 8) | p[0])); s->odd = 0; i = 1; }
    for (; i + 1u < n; i += 2u) prg_scan_word(s, (uint16_t)((p[i] << 8) | p[i + 1u]));
    if (i < n) { s->odd = 1; s->odd_byte = p[i]; }
}
/* text_tool: the program is a .TOS or .TTP. */
static inline int prg_scan_profile(const prg_scan_t *s, int text_tool)
{
    if (s->trap2 && (s->aes || s->vdi)) return PRG_PROFILE_WINDOW;
    if (text_tool && !s->hw && !s->ste && !s->super_calls) return PRG_PROFILE_WINDOW;
    if (s->ste || !s->hw) return PRG_PROFILE_STE;
    return PRG_PROFILE_ST;
}
#endif
