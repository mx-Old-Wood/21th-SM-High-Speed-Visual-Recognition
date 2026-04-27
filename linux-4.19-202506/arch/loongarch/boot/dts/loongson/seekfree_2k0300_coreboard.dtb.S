#include <asm-generic/vmlinux.lds.h>
.section .dtb.init.rodata,"a"
.balign STRUCT_ALIGNMENT
.global __dtb_seekfree_2k0300_coreboard_begin
__dtb_seekfree_2k0300_coreboard_begin:
.incbin "arch/loongarch/boot/dts/loongson/seekfree_2k0300_coreboard.dtb" 
__dtb_seekfree_2k0300_coreboard_end:
.global __dtb_seekfree_2k0300_coreboard_end
.balign STRUCT_ALIGNMENT
