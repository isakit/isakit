// A function that refers to symbols of other files.

  .intel_syntax noprefix
  .text
  .globl entry
  .type entry, @function
entry:
  sub rsp, 8
  call callee
  add rax, table[rip+8]
  mov rcx, other@GOTPCREL[rip]
  add rax, [rcx]
  add rsp, 8
  ret
  .size entry, .-entry

  .globl compare
  .type compare, @function
compare:
  cmp dword ptr table[rip], 5
  sete al
  ret
  .size compare, .-compare
