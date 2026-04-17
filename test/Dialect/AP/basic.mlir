// RUN: %sl-opt %s --verify-diagnostics | %sl-opt | FileCheck %s

// CHECK-LABEL: func.func @types
func.func @types(%a: !ap.int, %r: !ap.real) {
  // CHECK: %arg0: !ap.int
  // CHECK-SAME: %arg1: !ap.real
  return
}

// CHECK-LABEL: func.func @constant
func.func @constant() -> !ap.int {
  // CHECK: %[[C:.+]] = ap.constant 42 : !ap.int
  %c = ap.constant 42 : !ap.int
  return %c : !ap.int
}

// CHECK-LABEL: func.func @constant_negative
func.func @constant_negative() -> !ap.int {
  // CHECK: %[[C:.+]] = ap.constant -7 : !ap.int
  %c = ap.constant -7 : !ap.int
  return %c : !ap.int
}

// CHECK-LABEL: func.func @rconstant
func.func @rconstant() -> !ap.real {
  // CHECK: %[[R:.+]] = ap.rconstant 3 / 7 : !ap.real
  %r = ap.rconstant 3 / 7 : !ap.real
  return %r : !ap.real
}

// CHECK-LABEL: func.func @rconstant_gcd
func.func @rconstant_gcd() -> !ap.real {
  // CHECK: %[[R:.+]] = ap.rconstant 3 / 7 : !ap.real
  %r = ap.rconstant 6 / 14 : !ap.real
  return %r : !ap.real
}

// CHECK-LABEL: func.func @rconstant_neg_den
func.func @rconstant_neg_den() -> !ap.real {
  // CHECK: %[[R:.+]] = ap.rconstant -3 / 7 : !ap.real
  %r = ap.rconstant 3 / -7 : !ap.real
  return %r : !ap.real
}

// CHECK-LABEL: func.func @rconstant_zero
func.func @rconstant_zero() -> !ap.real {
  // CHECK: %[[R:.+]] = ap.rconstant 0 / 1 : !ap.real
  %r = ap.rconstant 0 / 5 : !ap.real
  return %r : !ap.real
}

// CHECK-LABEL: func.func @rconstant_both_neg
func.func @rconstant_both_neg() -> !ap.real {
  // CHECK: %[[R:.+]] = ap.rconstant 3 / 7 : !ap.real
  %r = ap.rconstant -3 / -7 : !ap.real
  return %r : !ap.real
}

// CHECK-LABEL: func.func @rconstant_one
func.func @rconstant_one() -> !ap.real {
  // CHECK: %[[R:.+]] = ap.rconstant 1 / 1 : !ap.real
  %r = ap.rconstant 5 / 5 : !ap.real
  return %r : !ap.real
}

// CHECK-LABEL: func.func @rconstant_large
func.func @rconstant_large() -> !ap.real {
  // CHECK: %[[R:.+]] = ap.rconstant 999999999 / 1000000000 : !ap.real
  %r = ap.rconstant 999999999 / 1000000000 : !ap.real
  return %r : !ap.real
}

// CHECK-LABEL: func.func @real_compare_all_preds
func.func @real_compare_all_preds(%a: !ap.real, %b: !ap.real) {
  // CHECK: ap.cmpr eq, %arg0, %arg1 : !ap.real
  %0 = ap.cmpr eq, %a, %b : !ap.real
  // CHECK: ap.cmpr ne, %arg0, %arg1 : !ap.real
  %1 = ap.cmpr ne, %a, %b : !ap.real
  // CHECK: ap.cmpr lt, %arg0, %arg1 : !ap.real
  %2 = ap.cmpr lt, %a, %b : !ap.real
  // CHECK: ap.cmpr le, %arg0, %arg1 : !ap.real
  %3 = ap.cmpr le, %a, %b : !ap.real
  // CHECK: ap.cmpr gt, %arg0, %arg1 : !ap.real
  %4 = ap.cmpr gt, %a, %b : !ap.real
  // CHECK: ap.cmpr ge, %arg0, %arg1 : !ap.real
  %5 = ap.cmpr ge, %a, %b : !ap.real
  return
}

// CHECK-LABEL: func.func @constant_zero
func.func @constant_zero() -> !ap.int {
  // CHECK: %[[C:.+]] = ap.constant 0 : !ap.int
  %c = ap.constant 0 : !ap.int
  return %c : !ap.int
}

// CHECK-LABEL: func.func @rconstant_negative
func.func @rconstant_negative() -> !ap.real {
  // CHECK: %[[R:.+]] = ap.rconstant -3 / 7 : !ap.real
  %r = ap.rconstant -3 / 7 : !ap.real
  return %r : !ap.real
}

// CHECK-LABEL: func.func @integer_arithmetic
func.func @integer_arithmetic(%a: !ap.int, %b: !ap.int) -> !ap.int {
  // CHECK: ap.addi %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %0 = ap.addi %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.subi %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %1 = ap.subi %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.muli %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %2 = ap.muli %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.divi %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %3 = ap.divi %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.floordivi %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %4 = ap.floordivi %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.ceildivi %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %5 = ap.ceildivi %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.remi %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %6 = ap.remi %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.modi %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %7 = ap.modi %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.powi %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %8 = ap.powi %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.shli %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %9 = ap.shli %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.shri %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %10 = ap.shri %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.mini %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %11 = ap.mini %a, %b : (!ap.int, !ap.int) -> !ap.int
  // CHECK: ap.maxi %arg0, %arg1 : (!ap.int, !ap.int) -> !ap.int
  %12 = ap.maxi %a, %b : (!ap.int, !ap.int) -> !ap.int
  return %0 : !ap.int
}

// CHECK-LABEL: func.func @integer_unary
func.func @integer_unary(%a: !ap.int) -> !ap.int {
  // CHECK: ap.negi %arg0 : (!ap.int) -> !ap.int
  %0 = ap.negi %a : (!ap.int) -> !ap.int
  // CHECK: ap.absi %arg0 : (!ap.int) -> !ap.int
  %1 = ap.absi %a : (!ap.int) -> !ap.int
  return %0 : !ap.int
}

// CHECK-LABEL: func.func @integer_compare
func.func @integer_compare(%a: !ap.int, %b: !ap.int) {
  // CHECK: ap.cmpi eq, %arg0, %arg1 : (!ap.int, !ap.int)
  %0 = ap.cmpi eq, %a, %b : (!ap.int, !ap.int)
  // CHECK: ap.cmpi ne, %arg0, %arg1 : (!ap.int, !ap.int)
  %1 = ap.cmpi ne, %a, %b : (!ap.int, !ap.int)
  // CHECK: ap.cmpi lt, %arg0, %arg1 : (!ap.int, !ap.int)
  %2 = ap.cmpi lt, %a, %b : (!ap.int, !ap.int)
  // CHECK: ap.cmpi le, %arg0, %arg1 : (!ap.int, !ap.int)
  %3 = ap.cmpi le, %a, %b : (!ap.int, !ap.int)
  // CHECK: ap.cmpi gt, %arg0, %arg1 : (!ap.int, !ap.int)
  %4 = ap.cmpi gt, %a, %b : (!ap.int, !ap.int)
  // CHECK: ap.cmpi ge, %arg0, %arg1 : (!ap.int, !ap.int)
  %5 = ap.cmpi ge, %a, %b : (!ap.int, !ap.int)
  return
}

// CHECK-LABEL: func.func @real_arithmetic
func.func @real_arithmetic(%a: !ap.real, %b: !ap.real) -> !ap.real {
  // CHECK: ap.addr %arg0, %arg1 : !ap.real
  %0 = ap.addr %a, %b : !ap.real
  // CHECK: ap.subr %arg0, %arg1 : !ap.real
  %1 = ap.subr %a, %b : !ap.real
  // CHECK: ap.mulr %arg0, %arg1 : !ap.real
  %2 = ap.mulr %a, %b : !ap.real
  // CHECK: ap.divr %arg0, %arg1 : !ap.real
  %3 = ap.divr %a, %b : !ap.real
  // CHECK: ap.minr %arg0, %arg1 : !ap.real
  %4 = ap.minr %a, %b : !ap.real
  // CHECK: ap.maxr %arg0, %arg1 : !ap.real
  %5 = ap.maxr %a, %b : !ap.real
  return %0 : !ap.real
}

// CHECK-LABEL: func.func @real_unary
func.func @real_unary(%a: !ap.real) -> !ap.real {
  // CHECK: ap.negr %arg0 : !ap.real
  %0 = ap.negr %a : !ap.real
  // CHECK: ap.absr %arg0 : !ap.real
  %1 = ap.absr %a : !ap.real
  return %0 : !ap.real
}

// CHECK-LABEL: func.func @real_powi
func.func @real_powi(%r: !ap.real, %n: !ap.int) -> !ap.real {
  // CHECK: ap.powr %arg0, %arg1 : !ap.real, !ap.int -> !ap.real
  %0 = ap.powr %r, %n : !ap.real, !ap.int -> !ap.real
  return %0 : !ap.real
}

// CHECK-LABEL: func.func @real_compare
func.func @real_compare(%a: !ap.real, %b: !ap.real) {
  // CHECK: ap.cmpr lt, %arg0, %arg1 : !ap.real
  %0 = ap.cmpr lt, %a, %b : !ap.real
  // CHECK: ap.cmpr ge, %arg0, %arg1 : !ap.real
  %1 = ap.cmpr ge, %a, %b : !ap.real
  return
}

// CHECK-LABEL: func.func @conversions
func.func @conversions(%i: !ap.int, %r: !ap.real, %hw: i32, %idx: index) {
  // CHECK: ap.int_to_real %arg0 : !ap.int -> !ap.real
  %0 = ap.int_to_real %i : !ap.int -> !ap.real
  // CHECK: ap.real_to_int %arg1 {rounding_mode = #ap<rounding_mode floor>} : !ap.real -> !ap.int
  %1 = ap.real_to_int %r {rounding_mode = #ap<rounding_mode floor>} : !ap.real -> !ap.int
  // CHECK: ap.extsi %arg2 : i32 -> !ap.int
  %2 = ap.extsi %hw : i32 -> !ap.int
  // CHECK: ap.extui %arg2 : i32 -> !ap.int
  %3 = ap.extui %hw : i32 -> !ap.int
  // CHECK: ap.trunci %arg0 : !ap.int -> i16
  %4 = ap.trunci %i : !ap.int -> i16
  // CHECK: ap.index_cast %arg3 : index -> !ap.int
  %5 = ap.index_cast %idx : index -> !ap.int
  // CHECK: ap.to_index %arg0 : !ap.int -> index
  %6 = ap.to_index %i : !ap.int -> index
  return
}

// CHECK-LABEL: func.func @real_to_int_modes
func.func @real_to_int_modes(%r: !ap.real) {
  // CHECK: ap.real_to_int %arg0 {rounding_mode = #ap<rounding_mode floor>} : !ap.real -> !ap.int
  %0 = ap.real_to_int %r {rounding_mode = #ap<rounding_mode floor>} : !ap.real -> !ap.int
  // CHECK: ap.real_to_int %arg0 {rounding_mode = #ap<rounding_mode ceil>} : !ap.real -> !ap.int
  %1 = ap.real_to_int %r {rounding_mode = #ap<rounding_mode ceil>} : !ap.real -> !ap.int
  // CHECK: ap.real_to_int %arg0 {rounding_mode = #ap<rounding_mode truncate>} : !ap.real -> !ap.int
  %2 = ap.real_to_int %r {rounding_mode = #ap<rounding_mode truncate>} : !ap.real -> !ap.int
  // CHECK: ap.real_to_int %arg0 {rounding_mode = #ap<rounding_mode nearest>} : !ap.real -> !ap.int
  %3 = ap.real_to_int %r {rounding_mode = #ap<rounding_mode nearest>} : !ap.real -> !ap.int
  return
}

// CHECK-LABEL: func.func @constrain_exact
func.func @constrain_exact(%v: !ap.int) -> !ap.int {
  %c32 = ap.constant 32 : !ap.int
  %c64 = ap.constant 64 : !ap.int
  // CHECK: ap.constrain %arg0, {%{{.*}}, %{{.*}}} : !ap.int
  %0 = ap.constrain %v, {%c32, %c64} : !ap.int
  return %0 : !ap.int
}

// CHECK-LABEL: func.func @constrain_range
func.func @constrain_range(%v: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  // CHECK: ap.constrain %arg0, [%{{.*}}, %{{.*}}] : !ap.int
  %0 = ap.constrain %v, [%c0, %c255] : !ap.int
  return %0 : !ap.int
}

// CHECK-LABEL: func.func @constrain_mixed
func.func @constrain_mixed(%v: !ap.int, %N: !ap.int) -> !ap.int {
  %c7 = ap.constant 7 : !ap.int
  %c1 = ap.constant 1 : !ap.int
  %c5 = ap.constant 5 : !ap.int
  %c20 = ap.constant 20 : !ap.int
  // CHECK: ap.constrain %arg0, {%{{.*}}}, [%{{.*}}, %{{.*}}], [%{{.*}}, %{{.*}}] : !ap.int
  %0 = ap.constrain %v, {%c7}, [%c1, %c5], [%c20, %N] : !ap.int
  return %0 : !ap.int
}

// CHECK-LABEL: func.func @arbitrary_int
func.func @arbitrary_int() -> !ap.int {
  // CHECK: %[[X:.+]] = ap.arbitrary : !ap.int
  %x = ap.arbitrary : !ap.int
  return %x : !ap.int
}

// CHECK-LABEL: func.func @arbitrary_real
func.func @arbitrary_real() -> !ap.real {
  // CHECK: %[[X:.+]] = ap.rarbitrary : !ap.real
  %x = ap.rarbitrary : !ap.real
  return %x : !ap.real
}

// Bitvector operations

// CHECK-LABEL: func.func @bits_type
func.func @bits_type(%a: !ap.bits) {
  // CHECK: %arg0: !ap.bits
  return
}

// CHECK-LABEL: func.func @bits_constant
func.func @bits_constant() -> !ap.bits {
  // CHECK: %[[C:.+]] = ap.bits.constant dense<[1, 0, 1, 1]> : !ap.bits
  %c = ap.bits.constant dense<[1, 0, 1, 1]> : !ap.bits
  return %c : !ap.bits
}

// CHECK-LABEL: func.func @bits_constant_single
func.func @bits_constant_single() -> !ap.bits {
  // CHECK: %[[C:.+]] = ap.bits.constant dense<[1]> : !ap.bits
  %c = ap.bits.constant dense<[1]> : !ap.bits
  return %c : !ap.bits
}

// CHECK-LABEL: func.func @bits_constant_zeros
func.func @bits_constant_zeros() -> !ap.bits {
  // CHECK: %[[C:.+]] = ap.bits.constant dense<[0, 0, 0]> : !ap.bits
  %c = ap.bits.constant dense<[0, 0, 0]> : !ap.bits
  return %c : !ap.bits
}

// CHECK-LABEL: func.func @bits_construction
func.func @bits_construction(%w: index) -> (index, !ap.bits, !ap.bits) {
  // CHECK: ap.bits.zeros %arg0 : !ap.bits
  %z = ap.bits.zeros %w : !ap.bits
  // CHECK: ap.bits.ones %arg0 : !ap.bits
  %o = ap.bits.ones %w : !ap.bits
  // CHECK: ap.bits.width %0 : index
  %ww = ap.bits.width %z : index
  return %ww, %z, %o : index, !ap.bits, !ap.bits
}

// CHECK-LABEL: func.func @bits_arithmetic
func.func @bits_arithmetic(%a: !ap.bits, %b: !ap.bits) {
  // CHECK: ap.bits.add %arg0, %arg1 : !ap.bits
  %0 = ap.bits.add %a, %b : !ap.bits
  // CHECK: ap.bits.mul %arg0, %arg1 : !ap.bits
  %1 = ap.bits.mul %a, %b : !ap.bits
  // CHECK: ap.bits.sub %arg0, %arg1 : !ap.bits
  %2 = ap.bits.sub %a, %b : !ap.bits
  // CHECK: ap.bits.divu %arg0, %arg1 : !ap.bits
  %3 = ap.bits.divu %a, %b : !ap.bits
  // CHECK: ap.bits.divs %arg0, %arg1 : !ap.bits
  %4 = ap.bits.divs %a, %b : !ap.bits
  // CHECK: ap.bits.modu %arg0, %arg1 : !ap.bits
  %5 = ap.bits.modu %a, %b : !ap.bits
  // CHECK: ap.bits.mods %arg0, %arg1 : !ap.bits
  %6 = ap.bits.mods %a, %b : !ap.bits
  return
}

// CHECK-LABEL: func.func @bits_bitwise
func.func @bits_bitwise(%a: !ap.bits, %b: !ap.bits) {
  // CHECK: ap.bits.and %arg0, %arg1 : !ap.bits
  %0 = ap.bits.and %a, %b : !ap.bits
  // CHECK: ap.bits.or %arg0, %arg1 : !ap.bits
  %1 = ap.bits.or %a, %b : !ap.bits
  // CHECK: ap.bits.xor %arg0, %arg1 : !ap.bits
  %2 = ap.bits.xor %a, %b : !ap.bits
  // CHECK: ap.bits.not %arg0 : !ap.bits
  %3 = ap.bits.not %a : !ap.bits
  return
}

// CHECK-LABEL: func.func @bits_shifts
func.func @bits_shifts(%bv: !ap.bits, %amt: index) {
  // CHECK: ap.bits.shl %arg0, %arg1 : !ap.bits
  %0 = ap.bits.shl %bv, %amt : !ap.bits
  // CHECK: ap.bits.lshr %arg0, %arg1 : !ap.bits
  %1 = ap.bits.lshr %bv, %amt : !ap.bits
  // CHECK: ap.bits.ashr %arg0, %arg1 : !ap.bits
  %2 = ap.bits.ashr %bv, %amt : !ap.bits
  return
}

// CHECK-LABEL: func.func @bits_icmp
func.func @bits_icmp(%a: !ap.bits, %b: !ap.bits) {
  // CHECK: ap.bits.icmp eq %arg0, %arg1 : !ap.bits
  %0 = ap.bits.icmp eq %a, %b : !ap.bits
  // CHECK: ap.bits.icmp ne %arg0, %arg1 : !ap.bits
  %1 = ap.bits.icmp ne %a, %b : !ap.bits
  // CHECK: ap.bits.icmp ult %arg0, %arg1 : !ap.bits
  %2 = ap.bits.icmp ult %a, %b : !ap.bits
  // CHECK: ap.bits.icmp ule %arg0, %arg1 : !ap.bits
  %3 = ap.bits.icmp ule %a, %b : !ap.bits
  // CHECK: ap.bits.icmp ugt %arg0, %arg1 : !ap.bits
  %4 = ap.bits.icmp ugt %a, %b : !ap.bits
  // CHECK: ap.bits.icmp uge %arg0, %arg1 : !ap.bits
  %5 = ap.bits.icmp uge %a, %b : !ap.bits
  // CHECK: ap.bits.icmp slt %arg0, %arg1 : !ap.bits
  %6 = ap.bits.icmp slt %a, %b : !ap.bits
  // CHECK: ap.bits.icmp sle %arg0, %arg1 : !ap.bits
  %7 = ap.bits.icmp sle %a, %b : !ap.bits
  // CHECK: ap.bits.icmp sgt %arg0, %arg1 : !ap.bits
  %8 = ap.bits.icmp sgt %a, %b : !ap.bits
  // CHECK: ap.bits.icmp sge %arg0, %arg1 : !ap.bits
  %9 = ap.bits.icmp sge %a, %b : !ap.bits
  return
}

// CHECK-LABEL: func.func @bits_manipulation
func.func @bits_manipulation(%bv: !ap.bits, %off: index, %len: index,
                             %val: !ap.bits, %cnt: index) {
  // CHECK: ap.bits.extract %arg0, %arg1, %arg2 : !ap.bits
  %0 = ap.bits.extract %bv, %off, %len : !ap.bits
  // CHECK: ap.bits.inject %arg0, %arg1, %arg3 : !ap.bits
  %1 = ap.bits.inject %bv, %off, %val : !ap.bits
  // CHECK: ap.bits.concat %arg0, %arg3 : !ap.bits
  %2 = ap.bits.concat %bv, %val : !ap.bits
  // CHECK: ap.bits.concat %arg0, %arg3, %arg0 : !ap.bits
  %3 = ap.bits.concat %bv, %val, %bv : !ap.bits
  // CHECK: ap.bits.replicate %arg0, %arg4 : !ap.bits
  %4 = ap.bits.replicate %bv, %cnt : !ap.bits
  // CHECK: ap.bits.reverse %arg0 : !ap.bits
  %5 = ap.bits.reverse %bv : !ap.bits
  // CHECK: ap.bits.parity %arg0 : i1
  %6 = ap.bits.parity %bv : i1
  return
}

// CHECK-LABEL: func.func @bits_size_changes
func.func @bits_size_changes(%bv: !ap.bits, %w: index) {
  // CHECK: ap.bits.zext %arg0, %arg1 : !ap.bits
  %0 = ap.bits.zext %bv, %w : !ap.bits
  // CHECK: ap.bits.sext %arg0, %arg1 : !ap.bits
  %1 = ap.bits.sext %bv, %w : !ap.bits
  // CHECK: ap.bits.trunc %arg0, %arg1 : !ap.bits
  %2 = ap.bits.trunc %bv, %w : !ap.bits
  return
}

// CHECK-LABEL: func.func @bits_static_conversions
func.func @bits_static_conversions(%bv: !ap.bits, %hw: i32) {
  // CHECK: ap.bits.from_static %arg1 : i32 -> !ap.bits
  %0 = ap.bits.from_static %hw : i32 -> !ap.bits
  // CHECK: ap.bits.to_static %arg0 : !ap.bits -> i32
  %1 = ap.bits.to_static %bv : !ap.bits -> i32
  return
}

// CHECK-LABEL: func.func @bits_ap_conversions
func.func @bits_ap_conversions(%bv: !ap.bits, %ai: !ap.int, %w: index) {
  // CHECK: ap.bits.from_int %arg1, %arg2 : (!ap.int, index) -> !ap.bits
  %0 = ap.bits.from_int %ai, %w : (!ap.int, index) -> !ap.bits
  // CHECK: ap.bits.to_uint %arg0 : !ap.bits -> !ap.int
  %1 = ap.bits.to_uint %bv : !ap.bits -> !ap.int
  // CHECK: ap.bits.to_sint %arg0 : !ap.bits -> !ap.int
  %2 = ap.bits.to_sint %bv : !ap.bits -> !ap.int
  return
}

// CHECK-LABEL: func.func @bits_constrain
func.func @bits_constrain(%bv: !ap.bits, %w: index) -> !ap.bits {
  // CHECK: ap.bits.constrain %arg0, %arg1 : !ap.bits
  %0 = ap.bits.constrain %bv, %w : !ap.bits
  return %0 : !ap.bits
}

// CHECK-LABEL: func.func @bits_arbitrary
func.func @bits_arbitrary(%w: index) -> !ap.bits {
  // CHECK: %[[X:.+]] = ap.bits.arbitrary %arg0 : !ap.bits
  %x = ap.bits.arbitrary %w : !ap.bits
  return %x : !ap.bits
}

// CHECK-LABEL: func.func @bits_arbitrary_static
func.func @bits_arbitrary_static() -> i32 {
  // CHECK: %[[X:.+]] = ap.bits.arbitrary_static : i32
  %x = ap.bits.arbitrary_static : i32
  return %x : i32
}
