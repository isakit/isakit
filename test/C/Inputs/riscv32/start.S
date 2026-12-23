# Calls main with the initial stack pointer, and exits with its result.
  .globl _start
_start:
  mv a0, sp
  call main
  li a7, 93
  ecall
