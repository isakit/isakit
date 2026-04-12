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
  // CHECK: ap.addi %arg0, %arg1 : !ap.int
  %0 = ap.addi %a, %b : !ap.int
  // CHECK: ap.subi %arg0, %arg1 : !ap.int
  %1 = ap.subi %a, %b : !ap.int
  // CHECK: ap.muli %arg0, %arg1 : !ap.int
  %2 = ap.muli %a, %b : !ap.int
  // CHECK: ap.divi %arg0, %arg1 : !ap.int
  %3 = ap.divi %a, %b : !ap.int
  // CHECK: ap.floordivi %arg0, %arg1 : !ap.int
  %4 = ap.floordivi %a, %b : !ap.int
  // CHECK: ap.ceildivi %arg0, %arg1 : !ap.int
  %5 = ap.ceildivi %a, %b : !ap.int
  // CHECK: ap.remi %arg0, %arg1 : !ap.int
  %6 = ap.remi %a, %b : !ap.int
  // CHECK: ap.modi %arg0, %arg1 : !ap.int
  %7 = ap.modi %a, %b : !ap.int
  // CHECK: ap.powi %arg0, %arg1 : !ap.int
  %8 = ap.powi %a, %b : !ap.int
  // CHECK: ap.shli %arg0, %arg1 : !ap.int
  %9 = ap.shli %a, %b : !ap.int
  // CHECK: ap.shri %arg0, %arg1 : !ap.int
  %10 = ap.shri %a, %b : !ap.int
  // CHECK: ap.mini %arg0, %arg1 : !ap.int
  %11 = ap.mini %a, %b : !ap.int
  // CHECK: ap.maxi %arg0, %arg1 : !ap.int
  %12 = ap.maxi %a, %b : !ap.int
  return %0 : !ap.int
}

// CHECK-LABEL: func.func @integer_unary
func.func @integer_unary(%a: !ap.int) -> !ap.int {
  // CHECK: ap.negi %arg0 : !ap.int
  %0 = ap.negi %a : !ap.int
  // CHECK: ap.absi %arg0 : !ap.int
  %1 = ap.absi %a : !ap.int
  return %0 : !ap.int
}

// CHECK-LABEL: func.func @integer_compare
func.func @integer_compare(%a: !ap.int, %b: !ap.int) {
  // CHECK: ap.cmpi eq, %arg0, %arg1 : !ap.int
  %0 = ap.cmpi eq, %a, %b : !ap.int
  // CHECK: ap.cmpi ne, %arg0, %arg1 : !ap.int
  %1 = ap.cmpi ne, %a, %b : !ap.int
  // CHECK: ap.cmpi lt, %arg0, %arg1 : !ap.int
  %2 = ap.cmpi lt, %a, %b : !ap.int
  // CHECK: ap.cmpi le, %arg0, %arg1 : !ap.int
  %3 = ap.cmpi le, %a, %b : !ap.int
  // CHECK: ap.cmpi gt, %arg0, %arg1 : !ap.int
  %4 = ap.cmpi gt, %a, %b : !ap.int
  // CHECK: ap.cmpi ge, %arg0, %arg1 : !ap.int
  %5 = ap.cmpi ge, %a, %b : !ap.int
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
