// RUN: %sl-opt --ap-expand-constraints %s | FileCheck %s

// Two discrete values: expanded to scf.if yielding ap.constant.
// CHECK-LABEL: func.func @two_values
// CHECK-NOT: ap.constrain
// CHECK: ap.cmpi eq
// CHECK: scf.if
// CHECK: } else {
// CHECK:   ap.constant 8
func.func @two_values(%n: !ap.int) -> !ap.int {
  %c4 = ap.constant 4 : !ap.int
  %c8 = ap.constant 8 : !ap.int
  %nc = ap.constrain %n, {%c4, %c8} : !ap.int
  return %nc : !ap.int
}

// Three discrete values: nested scf.if chain.
// CHECK-LABEL: func.func @three_values
// CHECK-NOT: ap.constrain
// CHECK: ap.cmpi eq
// CHECK: scf.if
// CHECK: } else {
// CHECK:   ap.cmpi eq
// CHECK:   scf.if
// CHECK:   } else {
// CHECK:     ap.constant 64
func.func @three_values(%n: !ap.int) -> !ap.int {
  %c16 = ap.constant 16 : !ap.int
  %c32 = ap.constant 32 : !ap.int
  %c64 = ap.constant 64 : !ap.int
  %nc = ap.constrain %n, {%c16, %c32, %c64} : !ap.int
  return %nc : !ap.int
}

// Small range: expanded.
// CHECK-LABEL: func.func @small_range
// CHECK-NOT: ap.constrain
// CHECK: ap.cmpi eq
// CHECK: scf.if
func.func @small_range(%n: !ap.int) -> !ap.int {
  %c1 = ap.constant 1 : !ap.int
  %c3 = ap.constant 3 : !ap.int
  %nc = ap.constrain %n, [%c1, %c3] : !ap.int
  return %nc : !ap.int
}

// Unconstrained: not expanded (no ap.constrain).
// CHECK-LABEL: func.func @unconstrained
// CHECK-NOT: scf.if
func.func @unconstrained(%n: !ap.int) -> !ap.int {
  return %n : !ap.int
}

// Large range (> max-values default 8): not expanded.
// CHECK-LABEL: func.func @large_range
// CHECK: ap.constrain
// CHECK-NOT: scf.if
func.func @large_range(%n: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %nc = ap.constrain %n, [%c0, %c255] : !ap.int
  return %nc : !ap.int
}

// Single value: no comparison, just a constant.
// CHECK-LABEL: func.func @single_value
// CHECK-NOT: ap.cmpi
// CHECK-NOT: scf.if
// CHECK-NOT: ap.constrain
// CHECK: ap.constant 42
func.func @single_value(%n: !ap.int) -> !ap.int {
  %c42 = ap.constant 42 : !ap.int
  %nc = ap.constrain %n, {%c42} : !ap.int
  return %nc : !ap.int
}

// Disjoint ranges that together are small enough.
// CHECK-LABEL: func.func @disjoint_ranges
// CHECK-NOT: ap.constrain
// CHECK: ap.cmpi eq
// CHECK: scf.if
func.func @disjoint_ranges(%n: !ap.int) -> !ap.int {
  %c1 = ap.constant 1 : !ap.int
  %c2 = ap.constant 2 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %c11 = ap.constant 11 : !ap.int
  %nc = ap.constrain %n, [%c1, %c2], [%c10, %c11] : !ap.int
  return %nc : !ap.int
}

// Exactly at the limit (8 values): expanded.
// CHECK-LABEL: func.func @at_limit
// CHECK: scf.if
// CHECK-NOT: ap.constrain
func.func @at_limit(%n: !ap.int) -> !ap.int {
  %c1 = ap.constant 1 : !ap.int
  %c8 = ap.constant 8 : !ap.int
  %nc = ap.constrain %n, [%c1, %c8] : !ap.int
  return %nc : !ap.int
}

// One over the limit (9 values): not expanded.
// CHECK-LABEL: func.func @over_limit
// CHECK: ap.constrain
func.func @over_limit(%n: !ap.int) -> !ap.int {
  %c1 = ap.constant 1 : !ap.int
  %c9 = ap.constant 9 : !ap.int
  %nc = ap.constrain %n, [%c1, %c9] : !ap.int
  return %nc : !ap.int
}

// Multiple constrain ops in the same function: both expanded.
// CHECK-LABEL: func.func @multiple_ops
// CHECK-NOT: ap.constrain
// CHECK: scf.if
// CHECK: scf.if
func.func @multiple_ops(%a: !ap.int, %b: !ap.int) -> (!ap.int, !ap.int) {
  %c4 = ap.constant 4 : !ap.int
  %c8 = ap.constant 8 : !ap.int
  %c16 = ap.constant 16 : !ap.int
  %c32 = ap.constant 32 : !ap.int
  %ac = ap.constrain %a, {%c4, %c8} : !ap.int
  %bc = ap.constrain %b, {%c16, %c32} : !ap.int
  return %ac, %bc : !ap.int, !ap.int
}

// ap.to_index on expanded constrain is sunk into the scf.if branches.
// CHECK-LABEL: func.func @subsumes_to_index
// CHECK-NOT: ap.constrain
// CHECK: scf.if
// CHECK:   ap.to_index
// CHECK: } else {
// CHECK:   ap.to_index
func.func @subsumes_to_index(%n: !ap.int) -> index {
  %c32 = ap.constant 32 : !ap.int
  %c64 = ap.constant 64 : !ap.int
  %nc = ap.constrain %n, {%c32, %c64} : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}

// Sink ap.bits ops into scf.if branches when the result is !ap.bits.
// CHECK-LABEL: func.func @sink_bits_ops
// CHECK: scf.if %arg0 -> (i4) {
// CHECK:   ap.bits.from_static
// CHECK:   ap.bits.extract
// CHECK:   ap.bits.to_static
// CHECK: } else {
// CHECK:   ap.bits.from_static
// CHECK:   ap.bits.extract
// CHECK:   ap.bits.to_static
func.func @sink_bits_ops(%arg0: i1) -> i4 {
  %c4_i4 = arith.constant 4 : i4
  %c8_i8 = arith.constant 8 : i8
  %c0 = arith.constant 0 : index
  %c4 = arith.constant 4 : index
  %0 = scf.if %arg0 -> (!ap.bits) {
    %3 = ap.bits.from_static %c4_i4 : i4 -> !ap.bits
    scf.yield %3 : !ap.bits
  } else {
    %3 = ap.bits.from_static %c8_i8 : i8 -> !ap.bits
    scf.yield %3 : !ap.bits
  }
  %1 = ap.bits.extract %0, %c0, %c4 : !ap.bits
  %2 = ap.bits.to_static %1 : !ap.bits -> i4
  return %2 : i4
}

// Don't sink when scf.if result is not an AP type.
// CHECK-LABEL: func.func @no_sink_non_ap
// CHECK: scf.if %arg0 -> (i32)
// CHECK-NOT: arith.addi
// CHECK: arith.addi
func.func @no_sink_non_ap(%arg0: i1, %arg1: i32) -> i32 {
  %0 = scf.if %arg0 -> (i32) {
    %c1 = arith.constant 1 : i32
    scf.yield %c1 : i32
  } else {
    %c2 = arith.constant 2 : i32
    scf.yield %c2 : i32
  }
  %1 = arith.addi %0, %arg1 : i32
  return %1 : i32
}

// Value 0 in constraint set.
// CHECK-LABEL: func.func @zero_value
// CHECK-NOT: ap.constrain
// CHECK: ap.cmpi eq
// CHECK: scf.if
// CHECK: } else {
// CHECK:   ap.constant 1
func.func @zero_value(%n: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c1 = ap.constant 1 : !ap.int
  %nc = ap.constrain %n, {%c0, %c1} : !ap.int
  return %nc : !ap.int
}
