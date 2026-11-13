/* include/prg_scan.h: the launch profile of a TOS program without TOS.CFG. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "prg_scan.h"

static int profile(const uint16_t *w, unsigned n, int tool, unsigned split)
{
    uint8_t b[256]; unsigned i; prg_scan_t s;
    for (i = 0; i < n; ++i) { b[2 * i] = (uint8_t)(w[i] >> 8); b[2 * i + 1] = (uint8_t)w[i]; }
    prg_scan_init(&s);
    if (split > 2 * n) split = 2 * n;
    prg_scan_feed(&s, b, split);                  /* chunk borders anywhere, odd too */
    prg_scan_feed(&s, b + split, 2 * n - split);
    return prg_scan_profile(&s, tool);
}
int main(void)
{
    /* GEM: move.w #200,d0 ; trap #2 */
    static const uint16_t gem[] = {0x303c, 0x00c8, 0x4e42, 0x4e75};
    /* ST game: Supexec; move.w #$777,$ffff8240.w ; move.b d0,$ffff8800.w */
    static const uint16_t st[] = {0x3f3c, 0x0026, 0x4e4e, 0x31fc, 0x0777, 0x8240, 0x11c0, 0x8800};
    /* STE demo: the same plus move.w #$0001,$ffff8900.w (DMA sound) */
    static const uint16_t ste[] = {0x31fc, 0x0777, 0x8240, 0x31fc, 0x0001, 0x8900};
    /* move.l #$...,$ffff8a00 (blitter, absolute long) */
    static const uint16_t blit[] = {0x23fc, 0x1234, 0x5678, 0xffff, 0x8a00};
    /* packed: nothing readable */
    static const uint16_t packed[] = {0x41fa, 0x0010, 0x6100, 0x0100, 0x1234, 0x5678};
    /* text tool: Cconws only */
    static const uint16_t tool[] = {0x4879, 0x0000, 0x0010, 0x3f3c, 0x0009, 0x4e41, 0x4e75};
    unsigned split;
    for (split = 0; split <= 16; ++split) {
        assert(profile(gem, 4, 0, split) == PRG_PROFILE_WINDOW);
        assert(profile(st, 8, 0, split) == PRG_PROFILE_ST);
        assert(profile(ste, 6, 0, split) == PRG_PROFILE_STE);
        assert(profile(blit, 5, 0, split) == PRG_PROFILE_STE);
        assert(profile(packed, 6, 0, split) == PRG_PROFILE_STE);
        assert(profile(tool, 7, 1, split) == PRG_PROFILE_WINDOW);   /* .TOS text tool */
        assert(profile(tool, 7, 0, split) == PRG_PROFILE_STE);      /* .PRG: exclusive */
        assert(profile(st, 8, 1, split) == PRG_PROFILE_ST);         /* .TOS game */
    }
    /* an immediate that looks like a register is not an address */
    {static const uint16_t imm[] = {0x303c, 0x8240, 0x4e75};
     prg_scan_t s; uint8_t b[6] = {0x30, 0x3c, 0x82, 0x40, 0x4e, 0x75};
     prg_scan_init(&s); prg_scan_feed(&s, b, 6); assert(s.hw == 0); (void)imm;}
    puts("prg_scan: GEM -> window, ST/STE registers, packed -> STE, text tools, chunk borders PASS");
    return 0;
}
