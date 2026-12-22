/* Links the system program into the RAM, above the space that QEMU takes for
   the device tree. */
ENTRY(_start)

SECTIONS {
  . = 0x40200000;
  .text : { *(.text.start) *(.text*) }
  .rodata : { *(.rodata*) }
  .data : { *(.data*) }
  .bss : { *(.bss*) *(COMMON) }
  . = ALIGN(4096);
  tables = .;
  . += 0x8000;
  . = ALIGN(16);
  . += 0x4000;
  stack_top = .;
  . += 0x1000;
  user_stack_top = .;
}
