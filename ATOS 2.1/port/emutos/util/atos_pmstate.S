/*
 * atos_pmstate.S - diagnostic: record the 68030 PMMU state as the world sees it
 *
 * EmuTOS encodes the 68030 control-register accesses as raw opcodes (see
 * include/asmdefs.h) because the assembler targets the 68000 by default; the
 * same approach is used here.  Results go to fixed TT-RAM addresses, because
 * writes to low ST-RAM from the world do not land (measured).
 *
 *   0x03F00410 = TC   0x03F00414 = VBR   0x03F00418 = SR
 *   0x03F0041c = TT0  0x03F00420 = TT1
 */
        .cpu 68030
        .text
        .globl  _atos_pmstate
_atos_pmstate:
        .dc.l   0xf0394200,0x03F00410   /* pmove %tc,(0x03F00410).l */
        .dc.l   0x4e7b0801              /* movec %vbr,%d0 */
        move.l  %d0,0x03F00414
        move.w  %sr,%d0
        move.l  %d0,0x03F00418
        .dc.l   0xf0394c00,0x03F0041c   /* pmove %tt0,(0x03F0041c).l */
        .dc.l   0xf0394e00,0x03F00420   /* pmove %tt1,(0x03F00420).l */
        rts
