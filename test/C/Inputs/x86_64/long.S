# Runs a MOV of a 64-bit immediate after six CS overrides, an instruction of
# 16 bytes, which is longer than x86-64 allows.
  .globl _start
_start:
  .byte 0x2e, 0x2e, 0x2e, 0x2e, 0x2e, 0x2e
  movabs $0x8877665544332211, %rax
  mov $60, %eax
  syscall
