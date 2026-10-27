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
        move.l  8(%sp),%a1              /* supervisor stack for the world */
        /* Level 6 must be allowed: the world's own VBL/Timer handlers are what
           drive its clock, and on real hardware a `stop #0x2000` inside EmuTOS
           is woken by them.  Masking everything (0x2700) leaves it asleep
           forever - measured, not guessed. */
        move.w  #0x2000,%sr
        movea.l %a1,%sp
        movea.l %a0,%a0
        jsr     (%a0)                   /* never returns */
1:      bra.s   1b
