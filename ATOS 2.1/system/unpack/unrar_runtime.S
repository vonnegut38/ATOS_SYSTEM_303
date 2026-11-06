/*
 * unrar_runtime.S - start-up of a SELF-RELOCATING ATOS application
 * (UNRAR.APP).  The RAR decoder is far bigger than the 32 KB a -mpcrel
 * 68000 program can reach, so this one is linked at 0 with ordinary
 * absolute addressing, and tools/mk_reloc.py appends the list of the 32-bit
 * absolute words (.reloc_table, zero-terminated).  The stub adds the load
 * address to each of them before anything else runs, then calls app_main.
 *
 * Only text/rodata/data are listed: .app_header and .app_policy keep their
 * link-time values, the kernel reads them as offsets.  The stub reads the
 * anchor words BEFORE the loop patches them, and is followed by padding so
 * no patched instruction can already sit in the 68030 instruction cache.
 */
    .section .app_header,"a"
    .ascii "ASYSAPP0"
    .word 1,32
#ifndef APP_STACK
#define APP_STACK 32768
#endif
    .long __app_file_end,__app_memory_end,app_entry,APP_STACK,0
    .section .text.startup,"ax"
    .globl app_entry
app_entry:
    lea     anchor(%pc),%a0
    move.l  %a0,%d0
    sub.l   (%a0),%d0               /* d0 = load address (linked at 0) */
    move.l  4(%a0),%d1              /* offset of .reloc_table */
    move.l  8(%a0),%d2              /* offset of app_main */
    movea.l %d0,%a1
    adda.l  %d1,%a1
1:  move.l  (%a1)+,%d1
    beq.s   2f
    movea.l %d0,%a2
    adda.l  %d1,%a2
    add.l   %d0,(%a2)
    bra.s   1b
2:  add.l   %d0,%d2
    movea.l %d2,%a2
    jsr     (%a2)
    move.l  %d0,%d1
    moveq   #0,%d0
    trap    #0
    illegal
    .balign 4
anchor:
    .long   anchor, __reloc_table, app_main
    .rept   12
    nop
    .endr
    .section .text,"ax"
    .globl gui_call
/* C ABI: call(number, d1, d2, a0, a1). Preserve all C callee-saved regs. */
gui_call:
    move.l %d2,-(%sp)
    move.l 8(%sp),%d0
    move.l 12(%sp),%d1
    move.l 16(%sp),%d2
    move.l 20(%sp),%a0
    move.l 24(%sp),%a1
    trap #0
    move.l (%sp)+,%d2
    rts
