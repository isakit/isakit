// One instruction for each relocation that a model supports, other than those
// of the global offset table.

  .text
  .globl all
  .type all, %function
all:
  adrp x1, table+0x1008
  add x1, x1, :lo12:table+0x1008
  ldrb w2, [x1, :lo12:table+3]
  ldrh w3, [x1, :lo12:table+6]
  ldr w4, [x1, :lo12:table-4]
  ldr x5, [x1, :lo12:table+8]
  ldr q0, [x1, :lo12:table+16]
  adr x6, near+5
  ldr x7, near-8
  bl far
  b.eq near
  tbz x7, #3, near+4
  adrp x8, below
  add x8, x8, :lo12:below
  adrp x9, table
  bl near-0x800
  add x1, x1, #4
  add x1, x1, x8
  mov x0, x1
  b far+8
  .size all, .-all

  .section .rodata.str1.1, "aMS", %progbits, 1
.Lhello:
  .asciz "hello"
.Llo:
  .asciz "lo"
  .section .rodata, "a", %progbits, unique, 1
.Lfirst:
  .quad 1
  .section .rodata, "a", %progbits, unique, 2
.Lsecond:
  .quad 2

  .text
  .globl strings
  .type strings, %function
strings:
  adrp x0, .Lhello
  adrp x1, .Llo
  ret
  .size strings, .-strings

  .globl same_name
  .type same_name, %function
same_name:
  adr x0, .Lfirst
  adr x1, .Lsecond
  ret
  .size same_name, .-same_name

  .globl got_addend
  .type got_addend, %function
got_addend:
  adrp x0, :got:table+16
  ret
  .size got_addend, .-got_addend

  .globl field
  .type field, %function
field:
  .reloc ., R_AARCH64_CALL26, far
  .inst 0x94000003
  ret
  .size field, .-field

  .globl generated
  .type generated, %function
generated:
  bl mk
  b rec
  .size generated, .-generated
