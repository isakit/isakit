// Runs the instructions of the cryptographic extensions, RDM, the dot
// products and I8MM, LRCPC and LRCPC2, FlagM and FlagM2, JSCVT, FRINTTS, SB,
// and DPB and DPB2 on four rotations of a table of operands, and writes their
// results and the flags they set to standard output. RNDR, whose value is random,
// writes only the flags it sets.
  .arch armv8.6-a+crypto+sha3+sm4+rng+i8mm+rcpc+flagm

  // Stores a vector register and a flags word.
  .macro result reg
  str q\reg, [x20], #16
  .endm

  .macro flags
  mrs x9, nzcv
  str x9, [x20], #8
  .endm

  // Stores the cumulative flags of FPSR and clears them.
  .macro fpsr
  mrs x9, fpsr
  str x9, [x20], #8
  msr fpsr, xzr
  .endm

  .globl _start
_start:
  adr x20, results
  mov x21, #0
1:
  // Loads the operands for this rotation.
  adr x19, operands
  add x19, x19, x21, lsl #4
  ldr q0, [x19]
  ldr q1, [x19, #16]
  ldr q2, [x19, #32]
  ldr q3, [x19, #48]
  ldr d8, [x19, #64]
  ldr x10, [x19]
  ldr x11, [x19, #8]
  adr x23, extra
  add x23, x23, x21, lsl #4
  ldr d9, [x23]
  ldr h5, [x23, #8]
  ldr h6, [x23, #10]

  // AES and PMULL.
  mov v4.16b, v0.16b
  aese v4.16b, v1.16b
  result 4
  mov v4.16b, v0.16b
  aesd v4.16b, v1.16b
  result 4
  aesmc v4.16b, v2.16b
  result 4
  aesimc v4.16b, v2.16b
  result 4
  pmull v4.1q, v0.1d, v1.1d
  result 4
  pmull2 v4.1q, v0.2d, v1.2d
  result 4

  // SHA1 and SHA256.
  mov v4.16b, v0.16b
  sha1c q4, s1, v2.4s
  result 4
  mov v4.16b, v0.16b
  sha1p q4, s1, v2.4s
  result 4
  mov v4.16b, v0.16b
  sha1m q4, s1, v2.4s
  result 4
  sha1h s4, s1
  result 4
  mov v4.16b, v0.16b
  sha1su0 v4.4s, v1.4s, v2.4s
  result 4
  mov v4.16b, v0.16b
  sha1su1 v4.4s, v1.4s
  result 4
  mov v4.16b, v0.16b
  sha256h q4, q1, v2.4s
  result 4
  mov v4.16b, v0.16b
  sha256h2 q4, q1, v2.4s
  result 4
  mov v4.16b, v0.16b
  sha256su0 v4.4s, v1.4s
  result 4
  mov v4.16b, v0.16b
  sha256su1 v4.4s, v1.4s, v2.4s
  result 4

  // SHA512 and SHA3.
  mov v4.16b, v0.16b
  sha512h q4, q1, v2.2d
  result 4
  mov v4.16b, v0.16b
  sha512h2 q4, q1, v2.2d
  result 4
  mov v4.16b, v0.16b
  sha512su0 v4.2d, v1.2d
  result 4
  mov v4.16b, v0.16b
  sha512su1 v4.2d, v1.2d, v2.2d
  result 4
  eor3 v4.16b, v0.16b, v1.16b, v2.16b
  result 4
  bcax v4.16b, v0.16b, v1.16b, v2.16b
  result 4
  rax1 v4.2d, v0.2d, v1.2d
  result 4
  xar v4.2d, v0.2d, v1.2d, #17
  result 4

  // SM3 and SM4.
  sm3ss1 v4.4s, v0.4s, v1.4s, v2.4s
  result 4
  mov v4.16b, v0.16b
  sm3tt1a v4.4s, v1.4s, v2.s[1]
  result 4
  mov v4.16b, v0.16b
  sm3tt1b v4.4s, v1.4s, v2.s[2]
  result 4
  mov v4.16b, v0.16b
  sm3tt2a v4.4s, v1.4s, v2.s[3]
  result 4
  mov v4.16b, v0.16b
  sm3tt2b v4.4s, v1.4s, v2.s[0]
  result 4
  mov v4.16b, v0.16b
  sm3partw1 v4.4s, v1.4s, v2.4s
  result 4
  mov v4.16b, v0.16b
  sm3partw2 v4.4s, v1.4s, v2.4s
  result 4
  mov v4.16b, v0.16b
  sm4e v4.4s, v1.4s
  result 4
  sm4ekey v4.4s, v0.4s, v1.4s
  result 4

  // RDM, which saturates and sets the cumulative saturation flag.
  msr fpsr, xzr
  mov v4.16b, v0.16b
  sqrdmlah v4.8h, v1.8h, v2.8h
  result 4
  fpsr
  mov v4.16b, v0.16b
  sqrdmlsh v4.4s, v1.4s, v2.4s
  result 4
  fpsr
  mov v4.16b, v0.16b
  sqrdmlah v4.4s, v1.4s, v2.s[3]
  result 4
  fpsr
  mov v4.16b, v0.16b
  sqrdmlsh h4, h5, h6
  result 4
  fpsr

  // The dot products and I8MM.
  mov v4.16b, v0.16b
  sdot v4.4s, v1.16b, v2.16b
  result 4
  mov v4.16b, v0.16b
  udot v4.4s, v1.16b, v2.4b[2]
  result 4
  mov v4.16b, v0.16b
  usdot v4.4s, v1.16b, v2.16b
  result 4
  mov v4.16b, v0.16b
  sudot v4.4s, v1.16b, v2.4b[1]
  result 4
  mov v4.16b, v0.16b
  smmla v4.4s, v1.16b, v2.16b
  result 4
  mov v4.16b, v0.16b
  ummla v4.4s, v1.16b, v2.16b
  result 4
  mov v4.16b, v0.16b
  usmmla v4.4s, v1.16b, v2.16b
  result 4

  // LRCPC and LRCPC2, whose accesses are aligned as acquire and release
  // accesses must be.
  ldapr x12, [x19]
  str x12, [x20], #8
  ldaprb w12, [x19]
  str x12, [x20], #8
  ldaprh w12, [x19]
  str x12, [x20], #8
  ldapur w12, [x19, #4]
  str x12, [x20], #8
  ldapursb x12, [x19, #5]
  str x12, [x20], #8
  ldapursh w12, [x19, #10]
  str x12, [x20], #8
  ldapursw x12, [x19, #4]
  str x12, [x20], #8
  stlur x10, [x20, #8]
  add x20, x20, #16

  // FlagM and FlagM2.
  msr nzcv, xzr
  cfinv
  flags
  rmif x10, #7, #0b1011
  flags
  setf8 w11
  flags
  setf16 w10
  flags
  cmp x10, x11
  axflag
  flags
  cmp x11, x10
  xaflag
  flags

  // JSCVT, whose Z flag says whether the conversion is exact.
  fjcvtzs w12, d8
  str x12, [x20], #8
  flags
  fpsr
  fjcvtzs w12, d9
  str x12, [x20], #8
  flags
  fpsr

  // FRINTTS.
  frint32z d4, d8
  str d4, [x20], #8
  frint32x d4, d8
  str d4, [x20], #8
  frint64z s4, s3
  str s4, [x20], #8
  frint64x v4.2d, v3.2d
  result 4
  frint32x v4.4s, v3.4s
  result 4
  fpsr

  // SB and DPB, which leave the state as it is.
  sb
  dc cvap, x20
  dc cvadp, x20

  add x21, x21, #1
  subs x22, x21, #4
  b.ne 1b

  // RNDR and RNDRRS clear NZCV when they succeed.
  mov x9, #0xf0000000
  msr nzcv, x9
  mrs x12, rndr
  flags
  msr nzcv, x9
  mrs x12, rndrrs
  flags

  // write(1, results, size)
  mov x0, #1
  adr x1, results
  sub x2, x20, x1
  mov x8, #64
  svc #0
  // exit(0)
  mov x0, #0
  mov x8, #93
  svc #0

  .balign 16
operands:
  .quad 0x0123456789abcdef, 0xfedcba9876543210
  .quad 0x7fff8000ffff0001, 0x8000000180007fff
  .quad 0xdeadbeefcafef00d, 0x0f1e2d3c4b5a6978
  .quad 0x41dfffffffc00000, 0xc1e0000000200000
  .quad 0x4effffff3f000000, 0xbf800001cf000000
  .quad 0x7ff8000000000001, 0xc3e0000000000000
  .quad 0x3fe8000000000000, 0x43dfffffffffffff
  .quad 0x00000000ffffffff, 0x8000000000000000
  .quad 0xfffffffffffffffe, 0x0000000000000003

  // For each rotation, an operand of FJCVTZS (-3.0, 2^32 + 5, 2^31 - 1, and
  // 1.5) and two halfwords of the scalar SQRDMLSH, which saturates in the
  // first rotation.
  .balign 16
extra:
  .quad 0xc008000000000000, 0x0000000080008000
  .quad 0x41f0000000500000, 0x000000007fff7fff
  .quad 0x41dfffffffc00000, 0x000000007fff8000
  .quad 0x3ff8000000000000, 0x0000000040004000

  .bss
  .balign 16
results:
  .space 16384
