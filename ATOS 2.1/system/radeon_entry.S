    .section .module_header,"a"
    .ascii "ASYSMOD0"
    .word 3
    .word 32
    .long __image_file_end
    .long 0
    .long radeon_module_entry
    .long __image_memory_end
    .long 0

    .section .text.startup,"ax"
    .globl radeon_module_entry
radeon_module_entry:
    /* Tail-call the C part with the module API pointer still in 4(%sp). */
    lea radeon_module_main(%pc),%a0
    jmp (%a0)
