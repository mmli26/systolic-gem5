OUTPUT_ARCH("riscv")
ENTRY(_start)
SECTIONS
{
  . = 0x80000000;
  .text.init : { *(.text.init) }
  .text      : { *(.text*) }
  .rodata    : { *(.rodata*) *(.srodata*) }
  .data      : { *(.data*) }
  __global_pointer$ = . + 0x800;
  .sdata     : { *(.sdata*) }
  . = ALIGN(8);
  __bss_start = .;
  .sbss      : { *(.sbss*) }
  .bss       : { *(.bss*) *(COMMON) }
  . = ALIGN(8);
  __bss_end = .;
  . = ALIGN(16);
  . = . + 0x10000;
  __stack_top = .;
}
