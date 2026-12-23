// A function long enough that fetch and step of its model are divided.

  .text
  .globl long
  .type long, %function
long:
  .set i, 0
  .rept 40
  add x0, x0, #i
  .set i, i + 1
  .endr
  ret
  .size long, .-long
