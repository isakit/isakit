// RUN: %sl-opt --ap-expand-to-index %s | FileCheck %s

// Two discrete values: expanded to scf.if.
// CHECK-LABEL: func.func @two_values
// CHECK: ap.cmpi eq
// CHECK: scf.if
// CHECK: arith.constant 4 : index
// CHECK: scf.yield
// CHECK: } else {
// CHECK: arith.constant 8 : index
// CHECK: scf.yield
func.func @two_values(%n: !ap.int) -> index {
  %c4 = ap.constant 4 : !ap.int
  %c8 = ap.constant 8 : !ap.int
  %nc = ap.constrain %n, {%c4, %c8} : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}

// Three discrete values: nested scf.if chain.
// CHECK-LABEL: func.func @three_values
// CHECK: ap.cmpi eq
// CHECK: scf.if
// CHECK: arith.constant 16 : index
// CHECK: } else {
// CHECK: ap.cmpi eq
// CHECK: scf.if
// CHECK: arith.constant 32 : index
// CHECK: } else {
// CHECK: arith.constant 64 : index
func.func @three_values(%n: !ap.int) -> index {
  %c16 = ap.constant 16 : !ap.int
  %c32 = ap.constant 32 : !ap.int
  %c64 = ap.constant 64 : !ap.int
  %nc = ap.constrain %n, {%c16, %c32, %c64} : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}

// Small range: expanded.
// CHECK-LABEL: func.func @small_range
// CHECK: ap.cmpi eq
// CHECK: scf.if
func.func @small_range(%n: !ap.int) -> index {
  %c1 = ap.constant 1 : !ap.int
  %c3 = ap.constant 3 : !ap.int
  %nc = ap.constrain %n, [%c1, %c3] : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}

// Unconstrained: not expanded (no ap.constrain).
// CHECK-LABEL: func.func @unconstrained
// CHECK: ap.to_index
func.func @unconstrained(%n: !ap.int) -> index {
  %idx = ap.to_index %n : !ap.int -> index
  return %idx : index
}

// Large range (> max-values default 8): not expanded.
// CHECK-LABEL: func.func @large_range
// CHECK: ap.to_index
func.func @large_range(%n: !ap.int) -> index {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %nc = ap.constrain %n, [%c0, %c255] : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}

// Single value: no comparison, just a constant.
// CHECK-LABEL: func.func @single_value
// CHECK-NOT: ap.cmpi
// CHECK-NOT: scf.if
// CHECK: arith.constant 42 : index
func.func @single_value(%n: !ap.int) -> index {
  %c42 = ap.constant 42 : !ap.int
  %nc = ap.constrain %n, {%c42} : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}

// Disjoint ranges that together are small enough.
// CHECK-LABEL: func.func @disjoint_ranges
// CHECK: ap.cmpi eq
// CHECK: scf.if
// CHECK: arith.constant 1
// CHECK: arith.constant 2
// CHECK: arith.constant 10
// CHECK: arith.constant 11
func.func @disjoint_ranges(%n: !ap.int) -> index {
  %c1 = ap.constant 1 : !ap.int
  %c2 = ap.constant 2 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %c11 = ap.constant 11 : !ap.int
  %nc = ap.constrain %n, [%c1, %c2], [%c10, %c11] : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}

// Exactly at the limit (8 values): expanded.
// CHECK-LABEL: func.func @at_limit
// CHECK: scf.if
// CHECK-NOT: ap.to_index
func.func @at_limit(%n: !ap.int) -> index {
  %c1 = ap.constant 1 : !ap.int
  %c8 = ap.constant 8 : !ap.int
  %nc = ap.constrain %n, [%c1, %c8] : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}

// One over the limit (9 values): not expanded.
// CHECK-LABEL: func.func @over_limit
// CHECK: ap.to_index
func.func @over_limit(%n: !ap.int) -> index {
  %c1 = ap.constant 1 : !ap.int
  %c9 = ap.constant 9 : !ap.int
  %nc = ap.constrain %n, [%c1, %c9] : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}

// Multiple to_index ops in the same function: both expanded.
// CHECK-LABEL: func.func @multiple_ops
// CHECK-NOT: ap.to_index
// CHECK: scf.if
// CHECK: scf.if
func.func @multiple_ops(%a: !ap.int, %b: !ap.int) -> (index, index) {
  %c4 = ap.constant 4 : !ap.int
  %c8 = ap.constant 8 : !ap.int
  %c16 = ap.constant 16 : !ap.int
  %c32 = ap.constant 32 : !ap.int
  %ac = ap.constrain %a, {%c4, %c8} : !ap.int
  %bc = ap.constrain %b, {%c16, %c32} : !ap.int
  %x = ap.to_index %ac : !ap.int -> index
  %y = ap.to_index %bc : !ap.int -> index
  return %x, %y : index, index
}

// Value 0 in constraint set.
// CHECK-LABEL: func.func @zero_value
// CHECK: ap.constant 0
// CHECK: ap.cmpi eq
// CHECK: scf.if
// CHECK: arith.constant 0 : index
// CHECK: arith.constant 1 : index
func.func @zero_value(%n: !ap.int) -> index {
  %c0 = ap.constant 0 : !ap.int
  %c1 = ap.constant 1 : !ap.int
  %nc = ap.constrain %n, {%c0, %c1} : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
}
