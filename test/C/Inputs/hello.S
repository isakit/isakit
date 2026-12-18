// Writes a greeting, sums the numbers from 1 to 10 in a loop, and exits with
// the sum as its status after passing it through the stack.
  .global _start
  .text
_start:
  mov x0, #1
  adr x1, message
  mov x2, #14
  mov x8, #64
  svc #0
  mov x3, #0
  mov x4, #10
1:
  add x3, x3, x4
  subs x4, x4, #1
  b.ne 1b
  bl finish
finish:
  str x3, [sp, #-16]!
  ldr x0, [sp], #16
  mov x8, #93
  svc #0
message:
  .ascii "hello, isakit\n"
