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
    bra.w   acia_entry              /* +12 */
    .globl  mstate_ptr
mstate_ptr:
    .long   0                       /* +16 filled by ATOS */
    .long   0x4d495252              /* +20 'MIRR' */
    bra.w   timerb_entry            /* +24 */
    .globl  mstack_ptr
mstack_ptr:
    .long   0                       /* +28 top of the mirror's TT-RAM stack (ATOS) */
    bra.w   resume_entry            /* +32 back to ATOS without a reboot */
    .globl  mresume_ptr
mresume_ptr:
    .long   0                       /* +36 st_resume_t * (ATOS), 0 = reboot only */
    .globl  mparams_ptr
mparams_ptr:
    .long   0                       /* +40 exclusive-mode parameters (TT layout, ATOS) */
    bra.w   timerc_entry            /* +44 STE: microwire shift (MFP vector 0x114) */
    bra.w   trace_entry             /* +48 STE: re-arm a trapped register page (vector 9) */
    bra.w   nmi_entry               /* +52 ATOS030 card: watchdog NMI (vector 31) */
    .long   mirror_abi              /* +56 ST_MIRROR_ABI (set in st_mirror.c) */
    .long   mirror_state_bytes      /* +60 sizeof(st_mirror_state_t) (st_mirror.c) */
    bra.w   st_setup                /* +64 setup (system/st_setup.c, st_kops.h) */

/*
 * launch(src, dst, bytes, entry, vbr): mask interrupts, install the VBR table,
 * copy the RAM-TOS image to its link address (this overwrites the ATOS kernel,
 * so every argument is in a register before the copy), clear the caches and
 * jump to the image's reset entry.  Never returns.
 */
launch_entry:
    /* exit without a reboot: the kernel's context and a copy of the memory
       the RAM-TOS and the game may overwrite (st_resume_t, filled by ATOS) */
    move.l  mresume_ptr(%pc),%a1
    tst.l   %a1
    beq.w   9f
    cmp.l   #0x5253554d,(%a1)
    bne.w   9f
    move.w  %sr,%d0
    move.w  #0x2700,%sr
    ext.l   %d0
    move.l  %d0,52(%a1)
    movem.l %d2-%d7/%a2-%a6,4(%a1)
    move.l  %sp,48(%a1)
    move.l  %usp,%a0
    move.l  %a0,132(%a1)
    .long   0x4e7a0801              /* movec vbr,d0 */
    move.l  %d0,56(%a1)
    .long   0x4e7a0002              /* movec cacr,d0 */
    move.l  %d0,60(%a1)
    lea     64(%a1),%a0
    .long   0xf0104200              /* pmove tc,(a0) */
    lea     68(%a1),%a0
    .long   0xf0104e00              /* pmove crp,(a0) */
    lea     76(%a1),%a0
    .long   0xf0100a00              /* pmove tt0,(a0) */
    lea     80(%a1),%a0
    .long   0xf0100e00              /* pmove tt1,(a0) */
    clr.l   84(%a1)
    move.l  88(%a1),%d1             /* regions: buffer <- source */
    lea     92(%a1),%a2
7:  subq.l  #1,%d1
    bmi.s   8f
    move.l  (%a2)+,%a3              /* buffer */
    move.l  (%a2)+,%a4              /* source */
    move.l  (%a2)+,%d2              /* bytes / 16 */
    lsr.l   #4,%d2
    beq.s   7b
6:  move.l  (%a4)+,(%a3)+
    move.l  (%a4)+,(%a3)+
    move.l  (%a4)+,(%a3)+
    move.l  (%a4)+,(%a3)+
    subq.l  #1,%d2
    bne.s   6b
    bra.s   7b
8:  move.l  #1,128(%a1)             /* snapshot taken */
    movem.l 4(%a1),%d2-%d7/%a2-%a6  /* the caller's registers again */
9:
    move.w  #0x2700,%sr
    move.l  20(%sp),%d0
    .long   0x4e7b0801              /* movec d0,vbr */
    move.l  4(%sp),%a0
    move.l  8(%sp),%a1
    move.l  12(%sp),%d1
    move.l  16(%sp),%a2
    /* what launch saw, for a debugger (TT, survives everything) */
    move.l  mparams_ptr(%pc),%a4    /* parameters (include/tt_layout.h) */
    move.l  %a0,0x20(%a4)
    move.l  %a1,0x24(%a4)
    move.l  %d1,0x28(%a4)
    move.l  %a2,0x2C(%a4)
    move.l  %d0,0x30(%a4)
    move.l  %sp,0x34(%a4)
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
    move.l  0x18(%a4),0x42e.w       /* phystop */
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
    tst.l   0x48(%a4)
    beq.s   5f
    lea     0x40(%a4),%a5
    .long   0xf0154c00              /* pmove (a5),crp */
    btst    #1,0x48(%a4)            /* TC.SRE (bit 25): supervisor root too */
    beq.s   6f
    lea     0xF8(%a4),%a5
    .long   0xf0154800              /* pmove (a5),srp */
6:
    /* TT0 (STE mode): instruction fetches below 16 MB bypass the tree.
       With 256-byte pages every fetch would need its own ATC entry (22 of
       them); code never runs from the I/O pages the tree is there for. */
    lea     0x4C(%a4),%a5
    .long   0xf0150800              /* pmove (a5),tt0 */
    lea     0x48(%a4),%a5
    .long   0xf0154000              /* pmove (a5),tc */
    .long   0xf0002400              /* pflusha */
5:  cmp.b   #0x44,6(%a4)            /* 'D': debug stop before the jump */
    bne.s   3f
    move.l  0x2170,0x38(%a4)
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
/* The mirror runs on its own stack in TT-RAM: the program's supervisor
   stack is in ST-RAM, and with the caches off every local of the mirror's
   loops went over the ST bus (an empty loop cost ~80 cycles a turn).  A VBL
   nested into the mirror (it lowers the IPL to 3) is already on that
   stack and stays there. */
mirror_post:
    movem.l %d0-%d7/%a0-%a6,-(%sp)
    move.l  mstack_ptr(%pc),%d1
    beq.s   1f                      /* no stack given: stay */
    move.l  %sp,%d0
    cmp.l   %d1,%d0
    bhi.s   2f                      /* above its top: not on it */
    move.l  %d1,%d2
    sub.l   #0x2000,%d2
    cmp.l   %d2,%d0
    bhi.s   1f                      /* already on it (nested VBL) */
2:  move.l  %d1,%a0
    move.l  %d0,-(%a0)              /* the program's stack pointer */
    move.l  %a0,%sp
    bsr.l   mirror_post_frame
    move.l  (%sp),%sp
    bra.s   3f
1:  bsr.l   mirror_post_frame
3:  movem.l (%sp)+,%d0-%d7/%a0-%a6
    rte

/* IKBD ACIA (MFP GPIP4, vector 0x118): the program's handler first, exactly
   as without ATOS, then mirror_acia() looks at the byte it received (the
   6850 keeps the last byte readable).  The ACIA status taken before the
   handler says whether there was a byte at all. */
acia_entry:
    move.l  %d0,-(%sp)
    moveq   #0,%d0
    move.b  0xfffffc00.w,%d0        /* status: reading it consumes nothing */
    move.l  %d0,-(%sp)
    move.w  #0x0118,-(%sp)          /* format 0, vector offset 0x118 */
    pea     acia_post(%pc)
    move.w  %sr,-(%sp)
    move.l  0x118.w,-(%sp)
    rts
acia_post:
    movem.l %d0-%d7/%a0-%a6,-(%sp)
    move.l  60(%sp),-(%sp)          /* status before the handler */
    bsr.l   mirror_acia
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d7/%a0-%a6
    addq.l  #4,%sp
    move.l  (%sp)+,%d0
    rte

/* MFP Timer B (vector 0x120), STE mode: a look at the video counter and
   the palette before the program's handler (mirror_tb_pre), the handler
   itself as without ATOS, then mirror_tb_post() notes a video counter the
   handler wrote (a split screen).  Only the C scratch registers are saved:
   Timer B can fire on every line. */
timerb_entry:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    bsr.l   mirror_tb_pre
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    move.w  #0x0120,-(%sp)          /* format 0, vector offset 0x120 */
    pea     timerb_post(%pc)
    move.w  %sr,-(%sp)
    move.l  0x120.w,-(%sp)
    rts
timerb_post:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    bsr.l   mirror_tb_post
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    rte

/* MFP Timer C (vector 0x114, 200 Hz), STE mode: the program's handler first,
   then mirror_tc_post() moves a microwire transfer on (mirror_mw_step).  It
   is the only regular interrupt above IPL 4: code that writes the LMC1992
   with the VBL masked and waits for the mask register to rotate and come
   back (Sea of Colour does) hung, the VBL never came. */
timerc_entry:
    move.w  #0x0114,-(%sp)          /* format 0, vector offset 0x114 */
    pea     timerc_post(%pc)
    move.w  %sr,-(%sp)
    move.l  0x114.w,-(%sp)
    rts
timerc_post:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    bsr.l   mirror_tc_post
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    rte

/* Trace (vector 9): the instruction that touched a trapped STE page has
   completed; mirror_trace() invalidates the page again.  Any other trace
   goes to the program's own handler. */
trace_entry:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    pea     16(%sp)                 /* exception frame */
    bsr.l   mirror_trace
    addq.l  #4,%sp
    tst.l   %d0
    movem.l (%sp)+,%d0-%d1/%a0-%a1  /* MOVEM leaves the CCR alone */
    bne.s   1f
    move.l  0x24.w,-(%sp)
    rts
1:  rte

/* Back to ATOS without a reboot (ESC ESC / Alt+F4 -> Y, or the program
   ended): copy the snapshot back over ST-RAM and the RAM-TOS window, restore
   the kernel's MMU, caches, VBR and registers and return from launch with
   d0 = 1.  The MFP sources are switched off here; the kernel sets up the
   chips again (st_excl.c).  Runs on the mirror's own TT-RAM stack. */
    .globl  mirror_resume
mirror_resume:
resume_entry:
    move.w  #0x2700,%sr
    bsr.l   mirror_nmi_off          /* card watchdog off before the kernel's VBR */
    move.l  mresume_ptr(%pc),%a1
    tst.l   %a1
    beq     mirror_reboot
    cmp.l   #1,128(%a1)
    bne     mirror_reboot
    move.l  mstack_ptr(%pc),%d0
    beq.s   1f
    move.l  %d0,%sp
1:  lea     zero_tc(%pc),%a0        /* MMU off while copying (identity) */
    .long   0xf0104000              /* pmove (a0),tc */
    .long   0xf0100800              /* pmove (a0),tt0 */
    .long   0xf0002400              /* pflusha */
    clr.b   0xfffffa07.w            /* MFP: no interrupt sources */
    clr.b   0xfffffa09.w
    clr.b   0xfffffa19.w            /* timers A, B stopped */
    clr.b   0xfffffa1b.w
    clr.b   0xfffffa0b.w            /* nothing pending / in service */
    clr.b   0xfffffa0d.w
    clr.b   0xfffffa0f.w
    clr.b   0xfffffa11.w
    move.b  #8,0xffff8800.w         /* YM: volumes 0 */
    clr.b   0xffff8802.w
    move.b  #9,0xffff8800.w
    clr.b   0xffff8802.w
    move.b  #10,0xffff8800.w
    clr.b   0xffff8802.w
    move.l  88(%a1),%d1             /* regions: source <- buffer */
    lea     92(%a1),%a2
7:  subq.l  #1,%d1
    bmi.s   8f
    move.l  (%a2)+,%a3              /* buffer */
    move.l  (%a2)+,%a4              /* source */
    move.l  (%a2)+,%d2
    lsr.l   #4,%d2
    beq.s   7b
6:  move.l  (%a3)+,(%a4)+
    move.l  (%a3)+,(%a4)+
    move.l  (%a3)+,(%a4)+
    move.l  (%a3)+,(%a4)+
    subq.l  #1,%d2
    bne.s   6b
    bra.s   7b
8:  lea     76(%a1),%a0
    .long   0xf0100800              /* pmove (a0),tt0 */
    lea     80(%a1),%a0
    .long   0xf0100c00              /* pmove (a0),tt1 */
    tst.l   64(%a1)                 /* the kernel's TC: enabled? */
    bpl.s   2f
    lea     68(%a1),%a0
    .long   0xf0104c00              /* pmove (a0),crp */
    lea     64(%a1),%a0
    .long   0xf0104000              /* pmove (a0),tc */
2:  .long   0xf0002400              /* pflusha */
    move.l  60(%a1),%d0
    or.l    #0x0808,%d0             /* clear both caches */
    .long   0x4e7b0002              /* movec d0,cacr */
    move.l  56(%a1),%d0
    .long   0x4e7b0801              /* movec d0,vbr */
    move.l  #1,84(%a1)
    move.l  132(%a1),%a0
    move.l  %a0,%usp
    movem.l 4(%a1),%d2-%d7/%a2-%a6
    move.l  48(%a1),%sp
    moveq   #1,%d0
    rts

/* Back to ATOS: a cold boot of the ROM (the ATOS BIOS), as the RAM-TOS does
   when its program ends (port/emutos bios.c): MMU off, VBR 0, reset vector. */
    .globl  mirror_reboot
mirror_reboot:
    move.w  #0x2700,%sr
    bsr.l   mirror_nmi_off          /* card watchdog off (its page is mapped yet) */
    lea     zero_tc(%pc),%a0
    .long   0xf0104000              /* pmove (a0),tc: MMU off */
    .long   0xf0100800              /* pmove (a0),tt0: off */
    moveq   #0,%d0
    .long   0x4e7b0801              /* movec d0,vbr */
    clr.l   0x426.w                 /* no reset hook */
    clr.l   0x420.w                 /* cold: no memvalid */
    /* RESET pulses the peripherals' reset line, as the reset button does:
       MFP (timers, interrupt enables), YM, IKBD, FDC, GLUE.  The game left
       its timers and interrupts running and the ATOS BIOS does not reset
       them itself; with them still firing the boot hung in the BIOS. */
    reset
    lea     0x1000.w,%sp
    move.l  0x00e00004,%a0
    jmp     (%a0)
zero_tc:
    .long   0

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

/* Level 7 from the ATOS030 card (vector 31): the watchdog ran out, so the
   VBL has not run for a few frames - the program sits with every interrupt
   masked.  mirror_nmi() looks at the keyboard (ESC ESC, Alt+F4) and may ask
   the exit question; it runs on the program's stack, as the VBL does. */
nmi_entry:
    movem.l %d0-%d7/%a0-%a6,-(%sp)
    bsr.l   mirror_nmi
    movem.l (%sp)+,%d0-%d7/%a0-%a6
    rte
