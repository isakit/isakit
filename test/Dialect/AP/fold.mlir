// RUN: isakit-opt %s --canonicalize --cse | FileCheck %s

// CHECK-LABEL: func.func @add_big
// CHECK: ap.int.constant 18446744073709551617
func.func @add_big() -> !ap.int {
  %c0 = ap.int.constant 18446744073709551616
  %c1 = ap.int.constant 1
  %r = ap.int.add %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @add_neg
// CHECK: ap.int.constant -2
func.func @add_neg() -> !ap.int {
  %c0 = ap.int.constant -5
  %c1 = ap.int.constant 3
  %r = ap.int.add %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @sub_min
// CHECK: ap.int.constant -9223372036854775808
func.func @sub_min() -> !ap.int {
  %c0 = ap.int.constant 0
  %c1 = ap.int.constant 9223372036854775808
  %r = ap.int.sub %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @mul_big
// CHECK: ap.int.constant 340282366920938463463374607431768211456
func.func @mul_big() -> !ap.int {
  %c0 = ap.int.constant 18446744073709551616
  %c1 = ap.int.constant 18446744073709551616
  %r = ap.int.mul %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @neg_min
// CHECK: ap.int.constant 128
func.func @neg_min() -> !ap.int {
  %c0 = ap.int.constant -128
  %r = ap.int.neg %c0
  return %r : !ap.int
}

// CHECK-LABEL: func.func @div_exact
// CHECK: ap.int.constant -3
func.func @div_exact() -> !ap.int {
  %c0 = ap.int.constant -12
  %c1 = ap.int.constant 4
  %r = ap.int.div %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @div_inexact
// CHECK: ap.int.div
func.func @div_inexact() -> !ap.int {
  %c0 = ap.int.constant 7
  %c1 = ap.int.constant 2
  %r = ap.int.div %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @fdiv_neg
// CHECK: ap.int.constant -4
func.func @fdiv_neg() -> !ap.int {
  %c0 = ap.int.constant -7
  %c1 = ap.int.constant 2
  %r = ap.int.fdiv %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @fdiv_zero
// CHECK: ap.int.fdiv
func.func @fdiv_zero() -> !ap.int {
  %c0 = ap.int.constant 7
  %c1 = ap.int.constant 0
  %r = ap.int.fdiv %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @mod_neg
// CHECK: ap.int.constant 2
func.func @mod_neg() -> !ap.int {
  %c0 = ap.int.constant -7
  %c1 = ap.int.constant 3
  %r = ap.int.mod %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @mod_pos
// CHECK: ap.int.constant 1
func.func @mod_pos() -> !ap.int {
  %c0 = ap.int.constant 7
  %c1 = ap.int.constant 3
  %r = ap.int.mod %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @pow_big
// CHECK: ap.int.constant 12157665459056928801
func.func @pow_big() -> !ap.int {
  %c0 = ap.int.constant 3
  %c1 = ap.int.constant 40
  %r = ap.int.pow %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @pow_neg_base
// CHECK: ap.int.constant -8
func.func @pow_neg_base() -> !ap.int {
  %c0 = ap.int.constant -2
  %c1 = ap.int.constant 3
  %r = ap.int.pow %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @pow_neg_exp
// CHECK: ap.int.pow
func.func @pow_neg_exp() -> !ap.int {
  %c0 = ap.int.constant 2
  %c1 = ap.int.constant -1
  %r = ap.int.pow %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @shl_big
// CHECK: ap.int.constant -3541774862152233910272
func.func @shl_big() -> !ap.int {
  %c0 = ap.int.constant -3
  %c1 = ap.int.constant 70
  %r = ap.int.shl %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @shr_neg
// CHECK: ap.int.constant -4
func.func @shr_neg() -> !ap.int {
  %c0 = ap.int.constant -7
  %c1 = ap.int.constant 1
  %r = ap.int.shr %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @shr_far
// CHECK: ap.int.constant 0
func.func @shr_far() -> !ap.int {
  %c0 = ap.int.constant 7
  %c1 = ap.int.constant 100
  %r = ap.int.shr %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @shr_far_neg
// CHECK: ap.int.constant -1
func.func @shr_far_neg() -> !ap.int {
  %c0 = ap.int.constant -7
  %c1 = ap.int.constant 100
  %r = ap.int.shr %c0, %c1
  return %r : !ap.int
}

// CHECK-LABEL: func.func @cmp_lt
// CHECK: arith.constant true
func.func @cmp_lt() -> i1 {
  %c0 = ap.int.constant -1
  %c1 = ap.int.constant 1180591620717411303424
  %r = ap.int.cmp lt, %c0, %c1
  return %r : i1
}

// CHECK-LABEL: func.func @cmp_ge
// CHECK: arith.constant false
func.func @cmp_ge() -> i1 {
  %c0 = ap.int.constant -1
  %c1 = ap.int.constant 1180591620717411303424
  %r = ap.int.cmp ge, %c0, %c1
  return %r : i1
}

// CHECK-LABEL: func.func @floor_log2
// CHECK: ap.int.constant 10
func.func @floor_log2() -> !ap.int {
  %c0 = ap.int.constant 1025
  %r = ap.int.floor_log2 %c0
  return %r : !ap.int
}

// CHECK-LABEL: func.func @int_extract_neg
// CHECK: ap.bits.constant 255 : i8
func.func @int_extract_neg() -> !ap.bits {
  %c0 = ap.int.constant -1
  %c1 = ap.int.constant 0
  %c2 = ap.int.constant 8
  %r = ap.int.extract %c0, %c1, %c2
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @int_extract_mid
// CHECK: ap.bits.constant 2 : i3
func.func @int_extract_mid() -> !ap.bits {
  %c0 = ap.int.constant 5
  %c1 = ap.int.constant 1
  %c2 = ap.int.constant 3
  %r = ap.int.extract %c0, %c1, %c2
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @int_extract_high
// CHECK: ap.bits.constant 3 : i2
func.func @int_extract_high() -> !ap.bits {
  %c0 = ap.int.constant -2
  %c1 = ap.int.constant 70
  %c2 = ap.int.constant 2
  %r = ap.int.extract %c0, %c1, %c2
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @bits_add_wrap
// CHECK: ap.bits.constant 0 : i4
func.func @bits_add_wrap() -> !ap.bits {
  %a = ap.bits.constant 15 : i4
  %b = ap.bits.constant 1 : i4
  %r = ap.bits.add %a, %b
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @bits_not
// CHECK: ap.bits.constant 10 : i4
func.func @bits_not() -> !ap.bits {
  %a = ap.bits.constant 5 : i4
  %r = ap.bits.not %a
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @bits_concat
// CHECK: ap.bits.constant 21 : i6
func.func @bits_concat() -> !ap.bits {
  %a = ap.bits.constant 5 : i4
  %b = ap.bits.constant 1 : i2
  %r = ap.bits.concat %a, %b
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @bits_extract
// CHECK: ap.bits.constant 5 : i3
func.func @bits_extract() -> !ap.bits {
  %a = ap.bits.constant 21 : i6
  %c0 = ap.int.constant 2
  %c1 = ap.int.constant 3
  %r = ap.bits.extract %a, %c0, %c1
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @bits_extract_oob
// CHECK: ap.bits.extract
func.func @bits_extract_oob() -> !ap.bits {
  %a = ap.bits.constant 21 : i6
  %c0 = ap.int.constant 5
  %c1 = ap.int.constant 3
  %r = ap.bits.extract %a, %c0, %c1
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @bits_insert
// CHECK: ap.bits.constant 6 : i6
func.func @bits_insert() -> !ap.bits {
  %a = ap.bits.constant 0 : i6
  %v = ap.bits.constant 3 : i2
  %c0 = ap.int.constant 1
  %r = ap.bits.insert %a, %c0, %v
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @to_uint
// CHECK: ap.int.constant 255
func.func @to_uint() -> !ap.int {
  %a = ap.bits.constant -1 : i8
  %r = ap.bits.to_uint %a
  return %r : !ap.int
}

// CHECK-LABEL: func.func @to_sint
// CHECK: ap.int.constant -1
func.func @to_sint() -> !ap.int {
  %a = ap.bits.constant -1 : i8
  %r = ap.bits.to_sint %a
  return %r : !ap.int
}

// CHECK-LABEL: func.func @to_sint_empty
// CHECK: ap.bits.to_sint
func.func @to_sint_empty() -> !ap.int {
  %a = ap.bits.constant 0 : i0
  %r = ap.bits.to_sint %a
  return %r : !ap.int
}

// CHECK-LABEL: func.func @bits_cmp
// CHECK: arith.constant false
func.func @bits_cmp() -> i1 {
  %a = ap.bits.constant 5 : i4
  %b = ap.bits.constant 6 : i4
  %r = ap.bits.cmp eq, %a, %b
  return %r : i1
}

// CHECK-LABEL: func.func @width_constant
// CHECK: ap.int.constant 4
func.func @width_constant() -> !ap.int {
  %a = ap.bits.constant 5 : i4
  %r = ap.bits.width %a
  return %r : !ap.int
}

// CHECK-LABEL: func.func @real_add
// CHECK: ap.real.constant 5/6
func.func @real_add() -> !ap.real {
  %a = ap.real.constant 1/2
  %b = ap.real.constant 1/3
  %r = ap.real.add %a, %b
  return %r : !ap.real
}

// CHECK-LABEL: func.func @real_sub
// CHECK: ap.real.constant 0
func.func @real_sub() -> !ap.real {
  %a = ap.real.constant 1/2
  %b = ap.real.constant 2/4
  %r = ap.real.sub %a, %b
  return %r : !ap.real
}

// CHECK-LABEL: func.func @real_mul
// CHECK: ap.real.constant -1/2
func.func @real_mul() -> !ap.real {
  %a = ap.real.constant -2/3
  %b = ap.real.constant 3/4
  %r = ap.real.mul %a, %b
  return %r : !ap.real
}

// CHECK-LABEL: func.func @real_div
// CHECK: ap.real.constant -2
func.func @real_div() -> !ap.real {
  %a = ap.real.constant 1/2
  %b = ap.real.constant -1/4
  %r = ap.real.div %a, %b
  return %r : !ap.real
}

// CHECK-LABEL: func.func @real_div_zero
// CHECK: ap.real.div
func.func @real_div_zero() -> !ap.real {
  %a = ap.real.constant 1/2
  %b = ap.real.constant 0
  %r = ap.real.div %a, %b
  return %r : !ap.real
}

// CHECK-LABEL: func.func @real_pow_neg
// CHECK: ap.real.constant 9/4
func.func @real_pow_neg() -> !ap.real {
  %a = ap.real.constant 2/3
  %c0 = ap.int.constant -2
  %r = ap.real.pow %a, %c0
  return %r : !ap.real
}

// CHECK-LABEL: func.func @real_pow_zero
// CHECK: ap.real.pow
func.func @real_pow_zero() -> !ap.real {
  %a = ap.real.constant 0
  %c0 = ap.int.constant -1
  %r = ap.real.pow %a, %c0
  return %r : !ap.real
}

// CHECK-LABEL: func.func @real_floor
// CHECK: ap.int.constant -4
func.func @real_floor() -> !ap.int {
  %a = ap.real.constant -7/2
  %r = ap.real.floor %a
  return %r : !ap.int
}

// CHECK-LABEL: func.func @real_ceil
// CHECK: ap.int.constant -3
func.func @real_ceil() -> !ap.int {
  %a = ap.real.constant -7/2
  %r = ap.real.ceil %a
  return %r : !ap.int
}

// CHECK-LABEL: func.func @real_trunc
// CHECK: ap.int.constant -3
func.func @real_trunc() -> !ap.int {
  %a = ap.real.constant -7/2
  %r = ap.real.trunc %a
  return %r : !ap.int
}

// CHECK-LABEL: func.func @real_cmp
// CHECK: arith.constant true
func.func @real_cmp() -> i1 {
  %a = ap.real.constant 1/3
  %b = ap.real.constant 1/2
  %r = ap.real.cmp lt, %a, %b
  return %r : i1
}

// CHECK-LABEL: func.func @real_from_int
// CHECK: ap.real.constant 5
func.func @real_from_int() -> !ap.real {
  %c0 = ap.int.constant 5
  %r = ap.real.from_int %c0
  return %r : !ap.real
}

// CHECK-LABEL: func.func @identities
// CHECK-SAME: (%[[X:.*]]: !ap.int, %[[B:.*]]: !ap.bits)
// CHECK-NEXT: return %[[X]], %[[X]], %[[X]], %[[B]], %[[B]], %[[B]]
func.func @identities(%x: !ap.int, %b: !ap.bits) -> (!ap.int, !ap.int, !ap.int, !ap.bits, !ap.bits, !ap.bits) {
  %0 = ap.int.constant 0
  %1 = ap.int.constant 1
  %a = ap.int.add %x, %0
  %m = ap.int.mul %x, %1
  %n = ap.int.neg %x
  %nn = ap.int.neg %n
  %w = ap.bits.width %b
  %e = ap.bits.extract %b, %0, %w
  %c = ap.bits.concat %b
  %t = ap.bits.not %b
  %tt = ap.bits.not %t
  return %a, %m, %nn, %e, %c, %tt : !ap.int, !ap.int, !ap.int, !ap.bits, !ap.bits, !ap.bits
}

// CHECK-LABEL: func.func @widths
// CHECK-SAME: (%[[X:.*]]: !ap.bits, %[[Y:.*]]: !ap.bits, %[[L:.*]]: !ap.int, %[[W:.*]]: !ap.int)
// CHECK-DAG: %[[WX:.*]] = ap.bits.width %[[X]]
// CHECK-DAG: %[[WY:.*]] = ap.bits.width %[[Y]]
// CHECK-DAG: %[[SUM:.*]] = ap.int.add %[[WX]], %[[WY]]
// CHECK-DAG: %[[C3:.*]] = ap.int.constant 3
// CHECK: return %[[C3]], %[[WX]], %[[SUM]], %[[W]]
func.func @widths(%x: !ap.bits, %y: !ap.bits, %lo: !ap.int, %w: !ap.int) -> (!ap.int, !ap.int, !ap.int, !ap.int) {
  %three = ap.int.constant 3
  %e = ap.bits.extract %x, %lo, %three
  %0 = ap.bits.width %e
  %s = ap.bits.add %x, %y
  %1 = ap.bits.width %s
  %c = ap.bits.concat %x, %y
  %2 = ap.bits.width %c
  %a = ap.bits.assume_width %x, %w
  %3 = ap.bits.width %a
  return %0, %1, %2, %3 : !ap.int, !ap.int, !ap.int, !ap.int
}

// CHECK-LABEL: func.func @assume_constant
// CHECK-NEXT: %[[C:.*]] = ap.int.constant 3
// CHECK-NEXT: return %[[C]]
func.func @assume_constant(%l: !ap.int, %h: !ap.int) -> !ap.int {
  %c = ap.int.constant 3
  %r = ap.int.assume %c in [%l to %h]
  return %r : !ap.int
}

// CHECK-LABEL: func.func @pow_zero
// CHECK-DAG: %[[I:.*]] = ap.int.constant 1
// CHECK-DAG: %[[R:.*]] = ap.real.constant 1
// CHECK: return %[[I]], %[[R]]
func.func @pow_zero() -> (!ap.int, !ap.real) {
  %b = ap.int.constant 4
  %z = ap.int.constant 0
  %i = ap.int.pow %b, %z
  %q = ap.real.constant -7/2
  %r = ap.real.pow %q, %z
  return %i, %r : !ap.int, !ap.real
}

// Zero-width slices at or past the top bit are empty.
// CHECK-LABEL: func.func @empty_slices
// CHECK: %[[E:.*]] = ap.bits.constant 0 : i0
// CHECK: return %[[E]], %[[E]]
func.func @empty_slices() -> (!ap.bits, !ap.bits) {
  %x = ap.bits.constant 5 : i4
  %four = ap.int.constant 4
  %ten = ap.int.constant 10
  %zero = ap.int.constant 0
  %five = ap.int.constant 5
  %a = ap.bits.extract %x, %four, %zero
  %b = ap.int.extract %five, %ten, %zero
  return %a, %b : !ap.bits, !ap.bits
}

// CHECK-LABEL: func.func @extract_parts
// CHECK-DAG: %[[X8:.*]] = ap.bits.assume_width %arg0
// CHECK-DAG: %[[V4:.*]] = ap.bits.assume_width %arg1
// CHECK: return %[[X8]], %[[V4]]
func.func @extract_parts(%x: !ap.bits, %v: !ap.bits, %y: !ap.bits) -> (!ap.bits, !ap.bits) {
  %c0 = ap.int.constant 0
  %c4 = ap.int.constant 4
  %c8 = ap.int.constant 8
  %x8 = ap.bits.assume_width %x, %c8
  %v4 = ap.bits.assume_width %v, %c4
  %k = ap.bits.constant 3 : i4
  %cat = ap.bits.concat %x8, %k
  %a = ap.bits.extract %cat, %c4, %c8
  %ins = ap.bits.insert %y, %c4, %v4
  %b = ap.bits.extract %ins, %c4, %c4
  return %a, %b : !ap.bits, !ap.bits
}

// Results beyond the folding limit stay unfolded.
// CHECK-LABEL: func.func @too_large
// CHECK: ap.int.mul
func.func @too_large() -> !ap.int {
  %one = ap.int.constant 1
  %n = ap.int.constant 65000
  %big = ap.int.shl %one, %n
  %r = ap.int.mul %big, %big
  return %r : !ap.int
}

// The width of a slice with a negative width is unspecified.
// CHECK-LABEL: func.func @negative_width
// CHECK: ap.bits.width
func.func @negative_width(%x: !ap.bits) -> !ap.int {
  %z = ap.int.constant 0
  %m = ap.int.constant -1
  %e = ap.bits.extract %x, %z, %m
  %w = ap.bits.width %e
  return %w : !ap.int
}

// Zero-width bitvectors fold like any other.
// CHECK-LABEL: func.func @zero_width
// CHECK-DAG: %[[X:.*]] = ap.bits.constant 5 : i4
// CHECK-DAG: %[[Z:.*]] = ap.int.constant 0
// CHECK: return %[[X]], %[[Z]], %[[X]]
func.func @zero_width() -> (!ap.bits, !ap.int, !ap.bits) {
  %e = ap.bits.constant 0 : i0
  %x = ap.bits.constant 5 : i4
  %zero = ap.int.constant 0
  %c = ap.bits.concat %e, %x, %e
  %u = ap.bits.to_uint %e
  %i = ap.bits.insert %x, %zero, %e
  return %c, %u, %i : !ap.bits, !ap.int, !ap.bits
}

// Bitvector folds give up past the folding limit.
// CHECK-LABEL: func.func @wide_bits
// CHECK: ap.bits.concat
// CHECK: ap.bits.not
func.func @wide_bits() -> (!ap.bits, !ap.bits) {
  %a = ap.bits.constant 1 : i40000
  %c = ap.bits.concat %a, %a
  %b = ap.bits.constant 1 : i70000
  %n = ap.bits.not %b
  return %c, %n : !ap.bits, !ap.bits
}

// Control-flow simplification treats a one-bit bitvector constant as a
// bitvector, never as a boolean.
// CHECK-LABEL: func.func @one_bit_constants
// CHECK: arith.select %{{.*}}, %{{.*}}, %{{.*}} : !ap.bits
func.func @one_bit_constants(%c: i1) -> !ap.bits {
  cf.cond_br %c, ^a, ^b
^a:
  %0 = ap.bits.constant 0 : i1
  cf.br ^j(%0 : !ap.bits)
^b:
  %1 = ap.bits.constant 1 : i1
  cf.br ^j(%1 : !ap.bits)
^j(%r: !ap.bits):
  return %r : !ap.bits
}

// Repeating a fact adds nothing.
// CHECK-LABEL: func.func @repeated_facts
// CHECK-COUNT-1: ap.bits.assume_width
// CHECK-COUNT-1: ap.int.assume
func.func @repeated_facts(%x: !ap.bits, %w: !ap.int, %n: !ap.int, %l: !ap.int, %h: !ap.int) -> (!ap.bits, !ap.int) {
  %a = ap.bits.assume_width %x, %w
  %b = ap.bits.assume_width %a, %w
  %c = ap.int.assume %n in [%l to %h]
  %d = ap.int.assume %c in [%l to %h]
  return %b, %d : !ap.bits, !ap.int
}

// Shifts, rotations, extensions, and replication of constants fold, and a
// shift by zero is the input.
// CHECK-LABEL: func.func @builtins
// CHECK-DAG: ap.bits.constant 8 : i4
// CHECK-DAG: ap.bits.constant 15 : i4
// CHECK-DAG: ap.bits.constant 9 : i4
// CHECK-DAG: ap.bits.constant 249 : i8
// CHECK-DAG: ap.bits.constant 153 : i8
// CHECK-DAG: ap.int.constant -3
// CHECK-NOT: ap.bits.shl
// CHECK-NOT: ap.bits.ashr
// CHECK-NOT: ap.bits.rotr
// CHECK-NOT: ap.bits.sext
// CHECK-NOT: ap.bits.replicate
// CHECK-NOT: ap.int.min
func.func @builtins(%x: !ap.bits) -> (!ap.bits, !ap.bits, !ap.bits, !ap.bits, !ap.bits, !ap.int, !ap.bits) {
  %b = ap.bits.constant 9 : i4
  %zero = ap.int.constant 0
  %three = ap.int.constant 3
  %seven = ap.int.constant 7
  %eight = ap.int.constant 8
  %m3 = ap.int.constant -3
  %shl = ap.bits.shl %b, %three
  %ashr = ap.bits.ashr %b, %seven
  %rot = ap.bits.rotr %b, %eight
  %sext = ap.bits.sext %b, %eight
  %rep = ap.bits.replicate %b, %eight
  %min = ap.int.min %three, %m3
  %same = ap.bits.shl %x, %zero
  return %shl, %ashr, %rot, %sext, %rep, %min, %same : !ap.bits, !ap.bits, !ap.bits, !ap.bits, !ap.bits, !ap.int, !ap.bits
}

// The positions of set bits and the count of set bits fold for constants,
// including the results for zero.
// CHECK-LABEL: func.func @bitscan
// CHECK-DAG: %[[THREE:.*]] = ap.int.constant 3
// CHECK-DAG: %[[ONE:.*]] = ap.int.constant 1
// CHECK-DAG: %[[TWO:.*]] = ap.int.constant 2
// CHECK-DAG: %[[MINUS:.*]] = ap.int.constant -1
// CHECK-DAG: %[[FOUR:.*]] = ap.int.constant 4
// CHECK-DAG: %[[ZERO:.*]] = ap.int.constant 0
// CHECK: return %[[THREE]], %[[ONE]], %[[TWO]], %[[MINUS]], %[[FOUR]], %[[ZERO]]
func.func @bitscan() -> (!ap.int, !ap.int, !ap.int, !ap.int, !ap.int, !ap.int) {
  %b = ap.bits.constant 10 : i4
  %z = ap.bits.constant 0 : i4
  %h = ap.bits.highest_set_bit %b
  %l = ap.bits.lowest_set_bit %b
  %c = ap.bits.count_ones %b
  %hz = ap.bits.highest_set_bit %z
  %lz = ap.bits.lowest_set_bit %z
  %cz = ap.bits.count_ones %z
  return %h, %l, %c, %hz, %lz, %cz : !ap.int, !ap.int, !ap.int, !ap.int, !ap.int, !ap.int
}

// A carry-less product of constants folds to a constant whose width is the
// sum of the widths of the operands.
// CHECK-LABEL: func.func @clmul
// CHECK: %[[P:.*]] = ap.bits.constant 497 : i12
// CHECK: %[[Z:.*]] = ap.bits.constant 0 : i8
// CHECK: return %[[P]], %[[Z]]
func.func @clmul() -> (!ap.bits, !ap.bits) {
  %a = ap.bits.constant 45 : i8
  %b = ap.bits.constant 13 : i4
  %z = ap.bits.constant 0 : i4
  %p = ap.bits.clmul %a, %b
  %q = ap.bits.clmul %z, %z
  return %p, %q : !ap.bits, !ap.bits
}
