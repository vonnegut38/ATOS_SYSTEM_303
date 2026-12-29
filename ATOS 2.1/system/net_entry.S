    .section .module_header,"a"
    .ascii "ASYSMOD0"
    .word 3
    .word 32
    .long __image_file_end
    .long 0
    .long net_module_entry
    .long __image_memory_end
    .long 0

    .section .text.startup,"ax"
    .globl net_module_entry
net_module_entry:
    lea net_module_main(%pc),%a0
    jmp (%a0)
