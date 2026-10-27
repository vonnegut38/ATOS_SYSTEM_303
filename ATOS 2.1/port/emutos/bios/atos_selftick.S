/* atos_selftick.S - test-only tick source for the standalone world
 *
 * The real world gets its 50 Hz tick from ATOS (Timer C -> atos_tick()).  The
 * standalone test has no host, so this drives atos_tick() from the machine's
 * own MFP Timer C exactly the way ATOS does: 200 Hz, vector 0x45.
 */
        .globl  _atos_selftick_isr
_atos_selftick_isr:
        movem.l %d0-%d1/%a0-%a1,-(%sp)
        bclr    #5,0xfffffa11           /* clear the timer C in-service bit */
        jsr     _atos_tick_isr
        jsr     _atos_ticks_consume
        movem.l (%sp)+,%d0-%d1/%a0-%a1
        rte
