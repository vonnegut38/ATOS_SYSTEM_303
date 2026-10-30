/* The exclusive-ST-mode mirror (build/system/st_mirror.bin) inside KERNEL.SYS;
   st_excl.c copies it to TT-RAM. */
    .section .rodata
    .balign 4
    .globl st_mirror_blob_start, st_mirror_blob_end
st_mirror_blob_start:
    .incbin "build/system/st_mirror.bin"
st_mirror_blob_end:
    .balign 4
