# Writes a message and exits with status 7, with no C library.
  .globl _start
_start:
  mov $1, %edi
  lea message(%rip), %rsi
  mov $15, %edx
  mov $1, %eax
  syscall
  mov $7, %edi
  mov $231, %eax
  syscall
  .section .rodata
message:
  .ascii "Hello, x86-64!\n"
