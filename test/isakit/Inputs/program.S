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

  .globl two_entry
  .type two_entry, %function
two_entry:
  cbz x0, .Ltwo_helper
  ret
  .size two_entry, .-two_entry

  .globl two_helper
  .type two_helper, %function
two_helper:
.Ltwo_helper:
  add x0, x0, #1
  .globl two_inner
  .type two_inner, %function
two_inner:
  ret
  .size two_inner, .-two_inner
  .size two_helper, .-two_helper

  .globl nonzero
  .type nonzero, %function
nonzero:
  cbnz x0, .Lnonzero_taken
  ret
.Lnonzero_taken:
  ret
  .size nonzero, .-nonzero

  .section .text.other, "ax", %progbits
  .globl other_section
  .type other_section, %function
other_section:
  ret
  .size other_section, .-other_section
