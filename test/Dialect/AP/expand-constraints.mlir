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

// Subsumes expand-to-index: ap.to_index on expanded constrain will see
// ap.constant values that fold during canonicalization.
// CHECK-LABEL: func.func @subsumes_to_index
// CHECK-NOT: ap.constrain
// CHECK: scf.if
// CHECK: ap.to_index
func.func @subsumes_to_index(%n: !ap.int) -> index {
  %c32 = ap.constant 32 : !ap.int
  %c64 = ap.constant 64 : !ap.int
  %nc = ap.constrain %n, {%c32, %c64} : !ap.int
  %idx = ap.to_index %nc : !ap.int -> index
  return %idx : index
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
