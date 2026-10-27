/*
 * world_jump.S - hand the machine over to the TOS world
 *
 * void world_jump(void *entry, void *stack);
 *
 * Everything ATOS needs from low memory has already been saved by the caller
 * (page 0 copy).  From here the kernel is out of the picture: the world owns
 * page 0 and the CPU.  There is no return path yet - that arrives with the
 * context switch (Timer C, page 0 swap), which is the next step.
 */
        .text
        .globl  world_jump
world_jump:
        move.l  4(%sp),%a0              /* entry point */
        /*
         * No stack switch here.  `movea.l %a1,%sp` was where the exception
         * appeared (the jsr after it was never executed - measured with a trace
         * breakpoint), and the world sets its own stack in its second
         * instruction (`lea _stktop,sp`), so switching here buys nothing and
         * costs a fault path.
         *
         * Level 6 must stay open: the world's VBL/Timer handlers drive its
         * clock and wake its `stop #0x2000`.
         */
        move.w  #0x2000,%sr
        jsr     (%a0)                   /* never returns */
1:      bra.s   1b

/*
 * world_trap - every exception vector while the world owns the machine
 *
 * It records the stack pointer and the first words of the exception frame,
 * then spins.  It lives in the kernel image on purpose: the earlier attempt put
 * the stub at 0x3F00 in the world's low area and the CPU faulted while
 * executing it (frame: PC=0x3F00, access address 0x3F00), so the address was
 * not a safe place for code.  Kernel text always is.
 */
        .globl  world_trap
world_trap:
        move.w  #0x2700,%sr             /* no interrupt storm while we record */
        tst.l   world_trap_seen
        bne.s   1f                      /* keep only the FIRST frame */
        move.l  #1,world_trap_seen
        lea     world_trap_frame,%a0
        move.l  %sp,(%a0)+
        move.l  (%sp),(%a0)+
        move.l  4(%sp),(%a0)+
        move.l  8(%sp),(%a0)+
        move.l  12(%sp),(%a0)+
        move.l  16(%sp),(%a0)+
1:      bra.s   1b
