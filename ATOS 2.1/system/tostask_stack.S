/* Helper for the launcher test: run a C function on a PRIVATE stack.
 *
 * A TOS launcher has to do three things in this order: move its stack out of
 * the block it is about to shrink, Mshrink() itself, then Pexec() the child.
 * The stack move cannot be written in C, because the compiler addresses locals
 * relative to SP (-fomit-frame-pointer); switching SP inside a C function turns
 * every local into garbage.  So the switch lives here, and the function that
 * runs on the new stack (run_body) uses globals only.
 *
 * void tostask_call_on_stack(void *newsp, void (*fn)(void));
 */
    .globl tostask_call_on_stack
tostask_call_on_stack:
    move.l  4(%sp),%a0            /* newsp */
    move.l  8(%sp),%a1            /* fn */
    movem.l %d2-%d7/%a2-%a6,-(%sp)   /* keep the C ABI: d2-d7/a2-a6 */
    move.l  %sp,%d1               /* old SP, parked ON THE NEW STACK below */
    move.l  %a0,%sp
    move.l  %d1,-(%sp)
    jsr     (%a1)                 /* fn() runs with the new stack */
    move.l  (%sp)+,%d1            /* fn must not have popped this slot */
    move.l  %d1,%sp
    movem.l (%sp)+,%d2-%d7/%a2-%a6
    rts
