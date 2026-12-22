// A program with the header of a Linux image for arm64, which checks that it
// runs at EL1 from the offset in its header with the device tree in x0, and
// prints the first word of the device tree.

.globl _start
_start:
0:
  b 1f
  .long 0
  // The offset from the start of the RAM, the size of the image in memory, and
  // the flags.
  .quad 0x80000
  .quad 0x10000
  .quad 0xa
  .quad 0, 0, 0
  .ascii "ARM\x64"
  .long 0
1:
  mov x1, #0x09000000
  ldr w2, [x0]
  str w2, [x1]
  lsr w2, w2, #8
  str w2, [x1]
  adr x3, 0b
  movz x4, #0x4008, lsl #16
  mov w5, #'+'
  cmp x3, x4
  b.eq 2f
  mov w5, #'-'
2:
  str w5, [x1]
  mov w2, #'\n'
  str w2, [x1]
  // SYSTEM_RESET of PSCI.
  movz w0, #0x8400, lsl #16
  movk w0, #0x0009
  hvc #0
