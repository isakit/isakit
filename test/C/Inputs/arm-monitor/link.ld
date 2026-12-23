/* Links the monitor into the RAM, above the space that QEMU takes for the
   device tree. */
ENTRY(_start)

SECTIONS {
  . = 0x40200000;
  .text : { *(.text.start) *(.text*) }
  .rodata : { *(.rodata*) }
  .data : { *(.data*) }
  .bss : { *(.bss*) *(COMMON) }
  . = ALIGN(4096);
  . += 0x4000;
  stack_top = .;
  . += 0x4000;
  lower_stack_top = .;
}
