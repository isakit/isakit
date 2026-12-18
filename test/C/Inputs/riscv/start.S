# Calls main with the argument count and the arguments, and exits with its
# result.
  .option norvc
  .globl _start
_start:
  ld a0, 0(sp)
  addi a1, sp, 8
  call main
  li a7, 93
  ecall
