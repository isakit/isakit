// Functions for the tests of --program on RISC-V.

  .text
  .globl sum_pair
  .type sum_pair, %function
sum_pair:
  ld a2, 0(a0)
  ld a3, 8(a0)
  add a2, a2, a3
  sd a2, 0(a1)
  ret
  .size sum_pair, .-sum_pair

  .globl nonzero
  .type nonzero, %function
nonzero:
  bnez a0, 1f
  ret
1:
  ret
  .size nonzero, .-nonzero

  .option push
  .option norvc
  .globl add_far
  .type add_far, %function
add_far:
  addi a0, a0, 1000
  ret
  .size add_far, .-add_far
  .option pop
