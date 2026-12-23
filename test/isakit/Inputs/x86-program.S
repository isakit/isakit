// Functions for the tests of --program on x86-64.

  .intel_syntax noprefix
  .text
  .globl sum_pair
  .type sum_pair, @function
sum_pair:
  mov rax, qword ptr [rdi]
  add rax, qword ptr [rdi + 8]
  mov qword ptr [rsi], rax
  ret
  .size sum_pair, .-sum_pair

  .globl nonzero
  .type nonzero, @function
nonzero:
  test rdi, rdi
  jne 1f
  xor eax, eax
  ret
1:
  mov eax, 1
  ret
  .size nonzero, .-nonzero

  .globl undefined
  .type undefined, @function
undefined:
  imul rax, rbx
  sete cl
  ret
  .size undefined, .-undefined

  .globl save
  .type save, @function
save:
  push rbx
  pop rbx
  ret
  .size save, .-save

  .p2align 4
mask:
  .quad 0x08090a0b0c0d0e0f, 0x0001020304050607
  .globl constant
  .type constant, @function
constant:
  movdqa xmm0, xmmword ptr [rip + mask]
  ret
  .size constant, .-constant

  .globl padded
  .type padded, @function
padded:
  // NOPs with an operand-size prefix, as compilers pad loops with.
  .byte 0x66, 0x90
  .byte 0x66, 0x0f, 0x1f, 0x44, 0x00, 0x00
  ret
  .size padded, .-padded

  .globl invalid
  .type invalid, @function
invalid:
  // PUSH ES, which is invalid in 64-bit mode.
  .byte 0x06
  ret
  .size invalid, .-invalid
