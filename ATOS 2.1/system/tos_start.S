/* Freestanding C entry for a TOS .PRG (A2).  The tool prepends the 0x601A
 * header, so this only has to call the C body and Pterm. */
    .section .text.startup,"ax"
    .globl _tos_start
_tos_start:
    /* Publish the basepage before any C code can clobber a3.  TOS leaves it in
       a3 at entry (asf_tos_enter sets it), but the C ABI does not promise that
       across a call, so a test program that needs its own basepage (Mshrink)
       reads this global instead of guessing. */
    move.l  %a3,tos_prg_basepage
    bsr     _tos_main
    move.w  #0,-(%sp)
    move.w  #0x4c,%d0
    trap    #1                  /* Pterm(0) */
    rts

    .section .bss
    .align 2
    .globl tos_prg_basepage
tos_prg_basepage:
    .space 4
