// Runs floating-point instructions under each of the 32 settings of the
// modes of FPCR, RMode, FZ, DN, and AHP, and writes their results, the
// cumulative flags of FPSR, and FPCR as read back after a write that also
// sets the trap enables, to standard output.
  .globl _start
_start:
  adr x19, operands
  adr x20, results
  mov x21, #0
1:
  // The modes, with the trap enables, which read as zero.
  lsl x22, x21, #22
  orr x22, x22, #0x1f00
  orr x22, x22, #0x8000
  msr fpcr, x22
  mrs x23, fpcr
  str x23, [x20], #8
  msr fpsr, xzr
  ldr d0, [x19]
  ldr d1, [x19, #8]
  ldr d2, [x19, #16]
  ldr d3, [x19, #24]
  ldr d4, [x19, #32]
  ldr d5, [x19, #40]
  ldr d16, [x19, #48]
  ldr d17, [x19, #56]
  ldr x24, [x19, #64]
  ldr d18, [x19, #72]
  // A sum that rounds up when rounding to nearest or toward plus infinity.
  fadd d6, d0, d1
  str d6, [x20], #8
  // A product of a denormal, which FZ flushes.
  fmul d6, d2, d4
  str d6, [x20], #8
  fdiv d6, d0, d5
  str d6, [x20], #8
  // A negative quotient, which rounding toward minus infinity and toward zero
  // tell apart.
  fdiv d6, d18, d5
  str d6, [x20], #8
  fsqrt d6, d4
  str d6, [x20], #8
  fmadd d6, d0, d1, d2
  str d6, [x20], #8
  frinti d6, d16
  str d6, [x20], #8
  // A signaling NaN, which DN replaces with the default NaN.
  fadd d6, d3, d0
  str d6, [x20], #8
  fdiv d7, d0, d5
  fcvt s6, d7
  str s6, [x20], #4
  // A value beyond the IEEE half-precision range, which AHP represents.
  fcvt h6, d17
  str h6, [x20], #4
  scvtf d6, x24
  str d6, [x20], #8
  mrs x23, fpsr
  str x23, [x20], #8
  add x21, x21, #1
  subs x25, x21, #32
  b.ne 1b
  msr fpcr, xzr
  // write(1, results, size)
  mov x0, #1
  adr x1, results
  sub x2, x20, x1
  mov x8, #64
  svc #0
  // exit(0)
  mov x0, #0
  mov x8, #93
  svc #0

  .balign 8
operands:
  // 1.0, 1.5 * 2^-53, the largest denormal, a signaling NaN with a payload,
  // 2 + 2^-51, 3.0, 2.5, 70000.0, 2^53 + 1, and -1.0
  .quad 0x3ff0000000000000
  .quad 0x3ca8000000000000
  .quad 0x000fffffffffffff
  .quad 0x7ff4000000000001
  .quad 0x4000000000000001
  .quad 0x4008000000000000
  .quad 0x4004000000000000
  .quad 0x40f1170000000000
  .quad 0x0020000000000001
  .quad 0xbff0000000000000

  .bss
  .balign 8
results:
  .space 4096
