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
        /* Record the state AT the jump, in RAM: breakpoints in this harness do
           not stop reliably at this instruction, and a fault here is exactly
           what we need to explain. */
        move.l  %a0,world_jump_log+0
        move.l  %sp,world_jump_log+4
        move.w  %sr,world_jump_log+8
        move.l  8(%sp),world_jump_log+10
        /*
         * Interrupts stay MASKED across the jump.  Opening level 6 here (0x2000
         * did) let an ATOS interrupt fire in the window before the world
         * installs its own handlers, and the transfer itself died - measured:
         * even a `jsr` to kernel code (world_probe) never executed.  The world
         * sets its own SR (0x2700) in its first instructions and opens
         * interrupts when it is ready, so nothing is lost.
         */
        move.w  #0x2700,%sr
        jsr     (%a0)                   /* never returns */
1:      bra.s   1b

/*
 * world_probe - a kernel-resident jump target, for one experiment:
 * if `jsr` reaches it, the jump mechanism is fine and the failure is in
 * executing from TT-RAM.
 */
        .globl  world_probe
world_probe:
        move.w  #0xbeef,0x3f18.w
2:      bra.s   2b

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
