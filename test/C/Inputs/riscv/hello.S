# Writes a message and exits with status 7, with no C library.
  .option norvc
  .globl _start
_start:
  li a0, 1
  la a1, message
  li a2, 13
  li a7, 64
  ecall
  li a0, 7
  li a7, 93
  ecall
  .section .rodata
message:
  .ascii "Hello, RISC!\n"
