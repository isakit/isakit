// Functions that follow AAPCS64, for proofs with the program logic.

  .text
  .type copy, %function
copy:
  cbz x2, .Lcopy_done
.Lcopy_loop:
  ldrb w3, [x1], #1
  strb w3, [x0], #1
  subs x2, x2, #1
  b.ne .Lcopy_loop
.Lcopy_done:
  ret
  .size copy, .-copy

  .type copy_word, %function
copy_word:
  stp x29, x30, [sp, #-16]!
  mov x2, #8
  bl copy
  ldp x29, x30, [sp], #16
  ret
  .size copy_word, .-copy_word
