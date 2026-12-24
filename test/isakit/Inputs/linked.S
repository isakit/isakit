// A function that refers to symbols of other files.

  .text
  .globl entry
  .type entry, %function
entry:
  stp x29, x30, [sp, #-16]!
  bl callee
  adrp x1, table+8
  ldr x1, [x1, :lo12:table+8]
  adrp x2, :got:other
  ldr x2, [x2, :got_lo12:other]
  ldr x2, [x2]
  add x0, x0, x1
  add x0, x0, x2
  ldp x29, x30, [sp], #16
  ret
  .size entry, .-entry

  // An addition with the opcode of the one that the linker completes.
  .globl address
  .type address, %function
address:
  adrp x0, table
  add x0, x0, :lo12:table
  add x0, x0, #4
  ret
  .size address, .-address

  .globl thread_local
  .type thread_local, %function
thread_local:
  add x0, x0, :tprel_hi12:variable
  ret
  .size thread_local, .-thread_local
