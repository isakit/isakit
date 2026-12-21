ENTRY(_start)
base = DEFINED(base) ? base : 0x80000000;
load = DEFINED(load) ? load : base;
SECTIONS {
  . = base;
  .text : AT(load) { *(.text.init) *(.text*) }
  .rodata : { *(.rodata*) *(.srodata*) }
  .data : { *(.data*) *(.sdata*) }
  .bss : { *(.bss*) *(.sbss*) }
  /DISCARD/ : { *(.note*) }
}
