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

/*
 * world_run_slice - run the windowed world until the next kernel Timer C tick
 *
 * void world_run_slice(void);   (called from the kernel main loop, supervisor)
 *
 * Saves the kernel context on the kernel stack, swaps page 0 to the world's and
 * resumes the world: the first time at its entry point, afterwards with the rte
 * frame that world_timer_c left on the world's own stack.  world_timer_c is
 * what returns here: it swaps page 0 back, reloads world_kernel_sp and does the
 * rts of this function.
 */
        .globl  world_run_slice
world_run_slice:
        movem.l %d2-%d7/%a2-%a6,-(%sp)
        move.w  %sr,-(%sp)
        move.l  %usp,%a0
        move.l  %a0,-(%sp)
        ori.w   #0x0700,%sr
        move.l  %sp,world_kernel_sp
        jsr     world_page0_to_world
        move.l  #1,g_world_in_slice
        tst.l   world_started
        bne.s   2f
        move.l  #1,world_started
        move.l  g_world_entry,%a0
        jmp     (%a0)                   /* world sets its own SP, SR, vectors */
2:      move.l  world_saved_usp,%a0
        move.l  %a0,%usp
        move.l  world_saved_sp,%sp
        movem.l (%sp)+,%d0-%d7/%a0-%a6
        rte

/*
 * world_timer_c - kernel Timer C while the world owns the CPU
 *
 * kernel_timer_c branches here first thing when g_world_in_slice is set.  The
 * interrupt frame is on the world's supervisor stack (the world runs in its own
 * supervisor or user mode).  Order matters:
 *   1. world page 0 still live: world_tick_isr() lets the world consume the
 *      tick (VBL queue, etv_timer) in its own context;
 *   2. the world's registers/USP/SSP are saved - the frame stays where it is
 *      and world_run_slice resumes it with rte;
 *   3. kernel page 0 back, then the kernel's own tick work (tick counter,
 *      irq_dispatch) and return into the main loop through world_run_slice.
 */
        .globl  world_timer_c
world_timer_c:
        movem.l %d0-%d7/%a0-%a6,-(%sp)
        bclr    #5,0xfffffa11
        tst.l   g_world_in_host_call
        beq.s   3f
        /* The world is inside a kernel service (its disk): no switch now.  The
           kernel's tick work still runs; the world catches the tick up later. */
        jsr     world_tick_isr
        addq.l  #1,kernel_timer_ticks
        move.l  #4,-(%sp)
        jsr     irq_dispatch
        addq.l  #4,%sp
        movem.l (%sp)+,%d0-%d7/%a0-%a6
        rte
3:
        jsr     world_tick_isr
        move.l  %usp,%a0
        move.l  %a0,world_saved_usp
        move.l  %sp,world_saved_sp
        clr.l   g_world_in_slice
        move.l  world_kernel_sp,%sp
        jsr     world_page0_to_atos
        addq.l  #1,kernel_timer_ticks
        move.l  #4,-(%sp)
        jsr     irq_dispatch
        addq.l  #4,%sp
        move.l  (%sp)+,%a0
        move.l  %a0,%usp
        move.w  (%sp)+,%sr
        movem.l (%sp)+,%d2-%d7/%a2-%a6
        rts
