/*
 * st_mirror_entry.S - fixed entry points of the exclusive-ST-mode mirror blob
 * (see include/st_mirror.h).  Linked at 0 and copied by ATOS to TT-RAM, so all
 * code here and in st_mirror.c is position independent.
 */
    .section .text.entry,"ax"
    .globl  mirror_base
mirror_base:
    bra.w   launch_entry            /* +0 */
    bra.w   vbl_entry               /* +4 */
    bra.w   buserr_entry            /* +8 */
    .long   0                       /* +12 */
    .globl  mstate_ptr
mstate_ptr:
    .long   0                       /* +16 filled by ATOS */
    .long   0x4d495252              /* +20 'MIRR' */

/*
 * launch(src, dst, bytes, entry, vbr): mask interrupts, install the VBR table,
 * copy the RAM-TOS image to its link address (this overwrites the ATOS kernel,
 * so every argument is in a register before the copy), clear the caches and
 * jump to the image's reset entry.  Never returns.
 */
launch_entry:
    move.w  #0x2700,%sr
    move.l  20(%sp),%d0
    .long   0x4e7b0801              /* movec d0,vbr */
    move.l  4(%sp),%a0
    move.l  8(%sp),%a1
    move.l  12(%sp),%d1
    move.l  16(%sp),%a2
    /* what launch saw, for a debugger (TT, survives everything) */
    move.l  %a0,0x03F08020
    move.l  %a1,0x03F08024
    move.l  %d1,0x03F08028
    move.l  %a2,0x03F0802C
    move.l  %d0,0x03F08030
    move.l  %sp,0x03F08034
    /* Boot the RAM-TOS like EmuTOS's own emutos.prg does (util/bootram.S):
       a first boot (no warm magic, no reset hook) but with VALID memory
       sysvars.  A RAM-TOS runs from the RAM it would size, so it must not
       reprogram the memory controller: EmuTOS writes $424 to it first thing
       and skips sizing when memvalid/memval2/memval3 are set - measured: with
       ATOS's $424 = 0 the controller went to 128 KB banks and the next
       instruction fetch was garbage.  No TT-RAM for it either ($5a8 = 0):
       the mirror lives there. */
    clr.l   0x6fc.w                 /* warm_magic */
    clr.l   0x426.w                 /* resvalid */
    move.b  0xffff8001.w,0x424.w    /* memctrl = what the BIOS programmed */
    move.l  0x03F08018,0x42e.w      /* phystop */
    move.l  #0x752019f3,0x420.w     /* memvalid */
    move.l  #0x237698aa,0x43a.w     /* memval2 */
    move.l  #0x5555aaaa,0x51a.w     /* memval3 */
    clr.l   0x5a8.w                 /* ramvalid: no alt-RAM */
    clr.l   0x5a4.w                 /* ramtop */
    addq.l  #3,%d1
    lsr.l   #2,%d1
1:  move.l  (%a0)+,(%a1)+
    subq.l  #1,%d1
    bne.s   1b
    move.l  #0x0808,%d0             /* CACR: clear I and D caches, caches off */
    .long   0x4e7b0002              /* movec d0,cacr */
    /* PMMU tree from ATOS (st_excl.c): 24-bit address mirror for programs
       that write $FFF8240-style addresses, empty ROM area -> zero page.
       TC = 0 in the parameters means no tree (no 68030 PMMU). */
    tst.l   0x03F08048
    beq.s   5f
    .long   0xf0394c00,0x03F08040   /* pmove 0x03F08040.l,crp */
    .long   0xf0394000,0x03F08048   /* pmove 0x03F08048.l,tc */
    .long   0xf0002400              /* pflusha */
5:  cmp.b   #0x44,0x03F08006        /* 'D': debug stop before the jump */
    bne.s   3f
    move.l  0x2170,0x03F08038
4:  bra.s   4b
3:  jmp     (%a2)

/* VBL (vector 28): the page-0 handler FIRST, then the mirror.  Games run
   their raster code inside the VBL (waiting for Timer B lines); mirroring
   before it shifted that code by the copy time, the raster wait missed its
   lines and the game's main loop starved (Track Force intro never read the
   keyboard).  A format-0 frame pointing at mirror_post makes the handler's
   RTE come back here; mirror_post then RTEs through the original frame. */
vbl_entry:
    move.w  #0x0070,-(%sp)          /* format 0, vector offset 0x70 */
    pea     mirror_post(%pc)
    move.w  %sr,-(%sp)              /* S=1, IPL 4 as taken */
    move.l  0x70.w,-(%sp)
    rts
mirror_post:
    movem.l %d0-%d7/%a0-%a6,-(%sp)
    bsr.l   mirror_frame
    movem.l (%sp)+,%d0-%d7/%a0-%a6
    rte

/* Bus error (vector 2): complete reads from the empty ROM area, else forward. */
buserr_entry:
    movem.l %d0-%d7/%a0-%a6,-(%sp)  /* 60 bytes: d0-d7 a0-a6 */
    move.l  %sp,%a0
    pea     60(%sp)                 /* exception frame */
    move.l  %a0,-(%sp)              /* saved registers */
    bsr.l   mirror_buserr
    addq.l  #8,%sp
    tst.l   %d0
    movem.l (%sp)+,%d0-%d7/%a0-%a6  /* MOVEM leaves the CCR alone */
    bne.s   2f
    move.l  0x8.w,-(%sp)
    rts
2:  rte
