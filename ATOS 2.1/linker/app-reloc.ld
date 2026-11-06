/* Self-relocating ATOS application (see system/unpack/unrar_runtime.S):
   like app-sys.ld, plus .reloc_table (filled by tools/mk_reloc.py) at the
   end of the file-backed image, before the policy words. */
OUTPUT_FORMAT("elf32-m68k")
OUTPUT_ARCH(m68k)
ENTRY(app_entry)
SECTIONS {
    . = 0;
    .app_header : { KEEP(*(.app_header)) }
    .text : { *(.text.startup) *(.text*) }
    __app_executable_end = .;
    .rodata : { *(.rodata*) }
    .data : {
        __app_writable_start = .;
        *(.data*)
    }
    .reloc_table : { . = ALIGN(4); __reloc_table = .; KEEP(*(.reloc_table)) }
    .app_policy : {
        LONG(0x41505732)
        LONG(__app_executable_end)
        LONG(__app_writable_start)
    }
    __app_file_end = .;
    .bss (NOLOAD) : { *(.bss*) *(COMMON) }
    __app_memory_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
