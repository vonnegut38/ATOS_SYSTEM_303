    .section .module_header,"a"
    .ascii "ASYSMOD0"
    .word 3
    .word 32
    .long __image_file_end
    .long 0
    .long usb_module_entry
    .long __image_memory_end
    .long 0

    .section .text.startup,"ax"
    .globl usb_module_entry
usb_module_entry:
    lea usb_module_main(%pc),%a0
    jmp (%a0)
