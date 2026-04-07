// RUN: %asl-opt --canonicalize %s | FileCheck %s

// -----
// Integer arithmetic folds
// -----

// CHECK-LABEL: func.func @fold_add_int
// CHECK:   %[[R:.*]] = asl.const.int 8
// CHECK:   return %[[R]]
func.func @fold_add_int() -> !asl.int {
  %c3 = asl.const.int 3
  %c5 = asl.const.int 5
  %0 = asl.add_int %c3, %c5 : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: func.func @fold_add_int_zero
// CHECK:   return %arg0
func.func @fold_add_int_zero(%x : !asl.int) -> !asl.int {
  %c0 = asl.const.int 0
  %0 = asl.add_int %x, %c0 : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: func.func @fold_sub_int_self
// CHECK:   %[[R:.*]] = asl.const.int 0
// CHECK:   return %[[R]]
func.func @fold_sub_int_self(%x : !asl.int) -> !asl.int {
  %0 = asl.sub_int %x, %x : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: func.func @fold_mul_int
// CHECK:   %[[R:.*]] = asl.const.int 21
// CHECK:   return %[[R]]
func.func @fold_mul_int() -> !asl.int {
  %c3 = asl.const.int 3
  %c7 = asl.const.int 7
  %0 = asl.mul_int %c3, %c7 : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: func.func @fold_mul_int_zero
// CHECK:   %[[R:.*]] = asl.const.int 0
// CHECK:   return %[[R]]
func.func @fold_mul_int_zero(%x : !asl.int) -> !asl.int {
  %c0 = asl.const.int 0
  %0 = asl.mul_int %x, %c0 : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: func.func @fold_mul_int_one
// CHECK:   return %arg0
func.func @fold_mul_int_one(%x : !asl.int) -> !asl.int {
  %c1 = asl.const.int 1
  %0 = asl.mul_int %x, %c1 : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: func.func @fold_neg_int
// CHECK:   %[[R:.*]] = asl.const.int -5
// CHECK:   return %[[R]]
func.func @fold_neg_int() -> !asl.int {
  %c5 = asl.const.int 5
  %0 = asl.neg_int %c5 : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: func.func @fold_div_int
// CHECK:   %[[R:.*]] = asl.const.int 3
// CHECK:   return %[[R]]
func.func @fold_div_int() -> !asl.int {
  %c10 = asl.const.int 10
  %c3 = asl.const.int 3
  %0 = asl.div_int %c10, %c3 : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: func.func @fold_exp_int_zero
// CHECK:   %[[R:.*]] = asl.const.int 1
// CHECK:   return %[[R]]
func.func @fold_exp_int_zero(%x : !asl.int) -> !asl.int {
  %c0 = asl.const.int 0
  %0 = asl.exp_int %x, %c0 : !asl.int
  return %0 : !asl.int
}

// -----
// Integer comparison folds
// -----

// CHECK-LABEL: func.func @fold_eq_int_self
// CHECK:   %[[R:.*]] = arith.constant true
// CHECK:   return %[[R]]
func.func @fold_eq_int_self(%x : !asl.int) -> i1 {
  %0 = asl.eq_int %x, %x : !asl.int
  return %0 : i1
}

// CHECK-LABEL: func.func @fold_lt_int_const
// CHECK:   %[[R:.*]] = arith.constant true
// CHECK:   return %[[R]]
func.func @fold_lt_int_const() -> i1 {
  %c3 = asl.const.int 3
  %c5 = asl.const.int 5
  %0 = asl.lt_int %c3, %c5 : !asl.int
  return %0 : i1
}

// -----
// Bitvector arithmetic folds
// -----

// CHECK-LABEL: func.func @fold_and_bits
// CHECK:   %[[R:.*]] = asl.const.bits 7 : !asl.bits<8>
// CHECK:   return %[[R]]
func.func @fold_and_bits() -> !asl.bits<8> {
  %c1 = asl.const.bits 15 : !asl.bits<8>
  %c2 = asl.const.bits 7 : !asl.bits<8>
  %0 = asl.and_bits %c1, %c2 : !asl.bits<8>
  return %0 : !asl.bits<8>
}

// CHECK-LABEL: func.func @fold_and_bits_self
// CHECK:   return %arg0
func.func @fold_and_bits_self(%x : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.and_bits %x, %x : !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: func.func @fold_xor_bits_self
// CHECK:   %[[R:.*]] = asl.const.bits 0 : !asl.bits<32>
// CHECK:   return %[[R]]
func.func @fold_xor_bits_self(%x : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.xor_bits %x, %x : !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: func.func @fold_or_bits_zero
// CHECK:   return %arg0
func.func @fold_or_bits_zero(%x : !asl.bits<16>) -> !asl.bits<16> {
  %c0 = asl.const.bits 0 : !asl.bits<16>
  %0 = asl.or_bits %x, %c0 : !asl.bits<16>
  return %0 : !asl.bits<16>
}

// CHECK-LABEL: func.func @fold_not_bits
// CHECK:   %[[R:.*]] = asl.const.bits 85 : !asl.bits<8>
// CHECK:   return %[[R]]
func.func @fold_not_bits() -> !asl.bits<8> {
  %c = asl.const.bits 170 : !asl.bits<8>
  %0 = asl.not_bits %c : !asl.bits<8>
  return %0 : !asl.bits<8>
}

// CHECK-LABEL: func.func @fold_sub_bits_self
// CHECK:   %[[R:.*]] = asl.const.bits 0 : !asl.bits<32>
// CHECK:   return %[[R]]
func.func @fold_sub_bits_self(%x : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.sub_bits %x, %x : !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: func.func @fold_eq_bits_self
// CHECK:   %[[R:.*]] = arith.constant true
// CHECK:   return %[[R]]
func.func @fold_eq_bits_self(%x : !asl.bits<32>) -> i1 {
  %0 = asl.eq_bits %x, %x : !asl.bits<32>
  return %0 : i1
}

// -----
// Real folds
// -----

// CHECK-LABEL: func.func @fold_add_real
// CHECK:   %[[R:.*]] = asl.const.real 5 / 6
// CHECK:   return %[[R]]
func.func @fold_add_real() -> !asl.real {
  %a = asl.const.real 1 / 2
  %b = asl.const.real 1 / 3
  %0 = asl.add_real %a, %b : !asl.real
  return %0 : !asl.real
}

// CHECK-LABEL: func.func @fold_mul_real
// CHECK:   %[[R:.*]] = asl.const.real 1 / 2
// CHECK:   return %[[R]]
func.func @fold_mul_real() -> !asl.real {
  %a = asl.const.real 2 / 3
  %b = asl.const.real 3 / 4
  %0 = asl.mul_real %a, %b : !asl.real
  return %0 : !asl.real
}

// CHECK-LABEL: func.func @fold_neg_real
// CHECK:   %[[R:.*]] = asl.const.real -3 / 7
// CHECK:   return %[[R]]
func.func @fold_neg_real() -> !asl.real {
  %a = asl.const.real 3 / 7
  %0 = asl.neg_real %a : !asl.real
  return %0 : !asl.real
}
