// Functions that follow the System V calling convention, for proofs with the
// program logic.

  .intel_syntax noprefix
  .text
  .type increment, @function
increment:
  lea rax, [rdi + 1]
  ret
  .size increment, .-increment

  .type increment_twice, @function
increment_twice:
  sub rsp, 8
  call increment
  mov rdi, rax
  call increment
  add rsp, 8
  ret
  .size increment_twice, .-increment_twice

  .type take, @function
take:
  xor eax, eax
  cmp rsi, rdi
  jae 1f
  mov rax, [rdx]
  test rax, rax
  mov [rdx], rsi
1:
  ret
  .size take, .-take

  .type save, @function
save:
  push rbx
  mov rbx, rdi
  cmovb rdi, rsi
  mov [rdx + rcx * 8], rdi
  pop rbx
  rep stosb
  ret
  .size save, .-save
