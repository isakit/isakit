// Instructions with the relocations that a model supports, other than those of
// the global offset table, and with immediates after their fields.

  .intel_syntax noprefix
  .text
  .globl all
  .type all, @function
all:
  call far
  lea rax, table[rip+0x1008]
  mov rcx, table[rip-4]
  mov dword ptr table[rip+4], 0x12345678
  cmp word ptr table[rip], 0x1234
  cmp byte ptr below[rip+2], 7
  movdqa xmm0, table[rip+16]
  je near
  lea rdx, below[rip]
  add rax, rcx
  add rax, rdx
  sub rax, 5
  xor ecx, ecx
  mov edx, 3
  inc rax
  dec rcx
  not rdx
  neg rcx
  jmp far+8
  .size all, .-all
