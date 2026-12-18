// Functions for the tests of --program.

  .text
  .globl sum_pair
  .type sum_pair, %function
sum_pair:
  ldr x2, [x0]
  ldr x3, [x0, #8]
  add x2, x2, x3
  str x2, [x1]
  ret
  .size sum_pair, .-sum_pair

  .globl unallocated
  .type unallocated, %function
unallocated:
  .inst 0x02000000
  ret
  .size unallocated, .-unallocated

  .globl call
  .type call, %function
call:
  bl external
  ret
  .size call, .-call

  .globl nosize
  .type nosize, %function
nosize:
  ret
