/* EmuTOS VDI running inside the ATOS kernel - first runtime step of the port.
 *
 * The VDI is linked into the kernel (fixed address: ATOS apps and modules are
 * PC-relative, EmuTOS is not - see docs/TOSBOX-PLAN-20261025.md).  This file is
 * the whole ATOS side of the VDI call: it owns the Line-A parameter block, sets
 * the screen base/size, and provides a self-test that draws a real figure so the
 * result can be measured from the emulator instead of "it compiled".
 *
 * The self-test deliberately draws only what the VDI itself must do: open a
 * workstation (1), fill a rectangle (11 with GDP 1 = BAR) and render text (8).
 * The pixel count/checksum it publishes tell whether the VDI wrote into the
 * buffer we handed it.
 */
#include <stdint.h>
#include "emutos.h"
#include "aesdefs.h"
#include "vdi_defs.h"
#include "gsxdefs.h"
#include "tosvars.h"

/* The GSX arrays are normally OWNED BY AES (aes/gemgraf.c, aes/gemgsxif.c), not
   by the VDI: the VDI only gets their addresses through the parameter block.
   Until AES is ported, this file is their owner.  Sizes match EmuTOS exactly. */
WORD contrl[12];
WORD intin[128];
WORD ptsin[20];
WORD intout[128];
WORD ptsout[128];
extern WORD *CONTRL, *INTIN, *PTSIN, *INTOUT, *PTSOUT;
extern UBYTE *v_bas_ad;
extern WORD v_lin_wr;
extern void GSX_ENTRY(void);

/* 640x400 mono: 80 bytes per line, the geometry the persona's window uses. */
#define TOSBOX_W 640
#define TOSBOX_H 400
#define TOSBOX_PITCH (TOSBOX_W / 8)

static UBYTE tosbox_vbuf[TOSBOX_PITCH * TOSBOX_H];
static uint32_t tosbox_pb[5];

/* Published for the harness (read with hatari-debug memdump on the symbols). */
uint32_t kdbg_tosbox_handle;
uint32_t kdbg_tosbox_pixels;
uint32_t kdbg_tosbox_sum;
uint32_t kdbg_tosbox_rc;

static void tosbox_gsx(void)
{
    /* GSX_ENTRY takes the parameter block in d1 and saves d1-d7/a0-a6 itself;
       the clobber list only has to cover what it may return (d0). */
    __asm__ __volatile__("move.l %0,%%d1\n\tjsr _GSX_ENTRY"
                         : : "g"((long)(uint32_t)tosbox_pb)
                         : "d0", "d1", "d2", "a0", "a1", "a2", "memory");
}
static void tosbox_vdi(uint16_t op, uint16_t npts, uint16_t nints, uint16_t sub)
{
    contrl[0] = (WORD)op;
    contrl[1] = (WORD)npts;
    contrl[2] = 0;
    contrl[3] = (WORD)nints;
    contrl[4] = 0;
    contrl[5] = (WORD)sub;
    tosbox_gsx();
}

/* Returns a short: the port objects are built with -mshort (EmuTOS ABI), where
   int is 16 bits, so the kernel-side prototype must say short too. */
unsigned short atos_vdi_selftest(void)
{
    WORD work_in[11], work_out[57];
    uint32_t i, n = 0, sum = 0;
    static const char text[] = "TOSBOX VDI";
    int k;

    for (i = 0; i < (uint32_t)sizeof(tosbox_vbuf); ++i) tosbox_vbuf[i] = 0u;
    v_bas_ad = tosbox_vbuf;
    v_lin_wr = TOSBOX_PITCH;

    /* Line-A pointer slots: the VDI asm reads CONTRL from here, and other
       drivers (AES later) expect the arrays to be addressable the same way. */
    CONTRL = contrl; INTIN = intin; PTSIN = ptsin; INTOUT = intout; PTSOUT = ptsout;

    tosbox_pb[0] = (uint32_t)(uintptr_t)contrl;
    tosbox_pb[1] = (uint32_t)(uintptr_t)intin;
    tosbox_pb[2] = (uint32_t)(uintptr_t)ptsin;
    tosbox_pb[3] = (uint32_t)(uintptr_t)intout;
    tosbox_pb[4] = (uint32_t)(uintptr_t)ptsout;

    /* v_opnwk: intin = work_in (11 words), intout = work_out, ptsout = +45.
       This is exactly what AES does in gemgsxif.c v_opnwk(). */
    for (k = 0; k < 11; ++k) work_in[k] = 1;
    work_in[0] = 0;                       /* device: screen */
    for (k = 0; k < 57; ++k) work_out[k] = 0;
    tosbox_pb[1] = (uint32_t)(uintptr_t)work_in;
    tosbox_pb[3] = (uint32_t)(uintptr_t)work_out;
    tosbox_pb[4] = (uint32_t)(uintptr_t)(work_out + 45);
    tosbox_vdi(1u, 0u, 11u, 0u);
    kdbg_tosbox_handle = (uint32_t)(uint16_t)contrl[6];
    tosbox_pb[1] = (uint32_t)(uintptr_t)intin;
    tosbox_pb[3] = (uint32_t)(uintptr_t)intout;
    tosbox_pb[4] = (uint32_t)(uintptr_t)ptsout;
    if (!contrl[6]) { kdbg_tosbox_rc = 2u; return 2u; }

    /* Filled rectangle over the whole surface (GDP 1 = BAR, colour 1 = ink). */
    ptsin[0] = 0; ptsin[1] = 0;
    ptsin[2] = (WORD)(TOSBOX_W - 1); ptsin[3] = (WORD)(TOSBOX_H - 1);
    intin[0] = 0;                          /* colour 0: leave the paper */
    tosbox_vdi(11u, 2u, 1u, 1u);

    /* Text: intin[0] = length, then the characters. */
    intin[0] = (WORD)(sizeof(text) - 1u);
    for (k = 0; k < (int)(sizeof(text) - 1u); ++k) intin[1 + k] = (WORD)text[k];
    ptsin[0] = 16; ptsin[1] = 32;
    tosbox_vdi(8u, 1u, (uint16_t)((sizeof(text) - 1u) + 1u), 0u);

    for (i = 0; i < (uint32_t)sizeof(tosbox_vbuf); ++i) {
        if (tosbox_vbuf[i]) { ++n; sum += (uint32_t)tosbox_vbuf[i] + i; }
    }
    kdbg_tosbox_pixels = n;
    kdbg_tosbox_sum = sum;
    kdbg_tosbox_rc = n ? 0u : 3u;
    return (unsigned short)(n ? 0u : 3u);
}
