/* Links the system program with its page tables at the address where the
   harness expects them, and with the note of the PVH entry of QEMU. */
ENTRY(start64)
PHDRS { all PT_LOAD FLAGS(7); note PT_NOTE FLAGS(4); }
SECTIONS {
  . = 0x100000;
  .tables : { *(.tables) } :all
  .note : { *(.note.Xen) } :all :note
  .text : { *(.text.start) *(.text*) } :all
  .rodata : { *(.rodata*) } :all
  .data : { *(.data*) } :all
  .bss : { *(.bss*) *(COMMON) } :all
  /DISCARD/ : { *(.comment) *(.note.GNU*) *(.eh_frame*) }
}
