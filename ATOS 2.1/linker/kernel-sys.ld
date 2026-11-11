OUTPUT_FORMAT("elf32-m68k")
OUTPUT_ARCH(m68k)
ENTRY(kernel_entry)
/*
 * KERNEL.SYS is loaded at 0x20000 (ST-RAM).  With TT-RAM present (68020/030,
 * >= 4 MB) kernel_entry copies [__kmove_start, __kmove_end) - the C code and
 * its constants - to TT-RAM and patches every absolute reference to it from
 * .kreloc (tools/mk_kreloc.py, two-pass link).  .text.startup (entry, ISR
 * stubs) and .data/.bss stay in ST-RAM.  .bss overlays .kreloc: the table is
 * used once, before the BSS is cleared.
 */
SECTIONS {
    . = 0x00020000;
    __image_start = .;
    .kernel_header : { KEEP(*(.kernel_header)) }
    .text : {
        *(.text.startup)
        . = ALIGN(16);
        __kmove_start = .;
        *(.text*) *(.rodata*)
        . = ALIGN(16);
        __kmove_end = .;
        . += 16;            /* a one-past-the-end pointer never lands on .data */
    }
    .data : { *(.data*) }
    . = ALIGN(4);
    __kreloc_start = .;
    .kreloc : { KEEP(*(.kreloc)) }
    __image_file_end = .;
    .bss __kreloc_start (NOLOAD) : { __bss_start = .; *(.bss*) *(COMMON); __bss_end = .; }
    __image_memory_end = MAX(., __image_file_end);
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
