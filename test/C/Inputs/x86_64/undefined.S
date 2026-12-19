# Runs MOVSHDUP, an instruction of SSE3, which the processor of the model
# does not implement.
  .globl _start
_start:
  movshdup %xmm1, %xmm0
  mov $60, %eax
  syscall
