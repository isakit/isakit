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

  // Adds the 256 bits in x4 to x7 to those in x0 to x3.
  .type add_words, %function
add_words:
  adds x0, x0, x4
  adcs x1, x1, x5
  adcs x2, x2, x6
  adcs x3, x3, x7
  cset x8, cs
  ret
  .size add_words, .-add_words

  // Returns the number of trailing zeros of x0.
  .type trailing_zeros, %function
trailing_zeros:
  rbit x0, x0
  clz x0, x0
  ret
  .size trailing_zeros, .-trailing_zeros
