// RUN: %sl-opt --ap-expand-to-index %s | FileCheck %s

// Two discrete values: expanded to scf.if.
// CHECK-LABEL: func.func @two_values
// CHECK-SAME: (%[[N:.*]]: !ap.int<4, 8>)
// CHECK: ap.cmpi eq, %[[N]]
// CHECK: scf.if
// CHECK: arith.constant 4 : index
// CHECK: scf.yield
// CHECK: } else {
// CHECK: arith.constant 8 : index
// CHECK: scf.yield
func.func @two_values(%n: !ap.int<4, 8>) -> index {
  %idx = ap.to_index %n : !ap.int<4, 8> -> index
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
func.func @three_values(%n: !ap.int<16, 32, 64>) -> index {
  %idx = ap.to_index %n : !ap.int<16, 32, 64> -> index
  return %idx : index
}

// Small range: expanded.
// CHECK-LABEL: func.func @small_range
// CHECK: ap.cmpi eq
// CHECK: scf.if
func.func @small_range(%n: !ap.int<1 to 3>) -> index {
  %idx = ap.to_index %n : !ap.int<1 to 3> -> index
  return %idx : index
}

// Unconstrained: not expanded.
// CHECK-LABEL: func.func @unconstrained
// CHECK: ap.to_index
func.func @unconstrained(%n: !ap.int) -> index {
  %idx = ap.to_index %n : !ap.int -> index
  return %idx : index
}

// Large range (> max-values default 8): not expanded.
// CHECK-LABEL: func.func @large_range
// CHECK: ap.to_index
func.func @large_range(%n: !ap.int<0 to 255>) -> index {
  %idx = ap.to_index %n : !ap.int<0 to 255> -> index
  return %idx : index
}

// Single value: no comparison, just a constant.
// CHECK-LABEL: func.func @single_value
// CHECK-NOT: ap.cmpi
// CHECK-NOT: scf.if
// CHECK: %[[C:.*]] = arith.constant 42 : index
// CHECK: return %[[C]]
func.func @single_value(%n: !ap.int<42>) -> index {
  %idx = ap.to_index %n : !ap.int<42> -> index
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
func.func @disjoint_ranges(%n: !ap.int<1 to 2, 10 to 11>) -> index {
  %idx = ap.to_index %n : !ap.int<1 to 2, 10 to 11> -> index
  return %idx : index
}

// Exactly at the limit (8 values): expanded.
// CHECK-LABEL: func.func @at_limit
// CHECK: scf.if
// CHECK-NOT: ap.to_index
func.func @at_limit(%n: !ap.int<1 to 8>) -> index {
  %idx = ap.to_index %n : !ap.int<1 to 8> -> index
  return %idx : index
}

// One over the limit (9 values): not expanded.
// CHECK-LABEL: func.func @over_limit
// CHECK: ap.to_index
func.func @over_limit(%n: !ap.int<1 to 9>) -> index {
  %idx = ap.to_index %n : !ap.int<1 to 9> -> index
  return %idx : index
}

// Multiple to_index ops in the same function: both expanded.
// CHECK-LABEL: func.func @multiple_ops
// CHECK-NOT: ap.to_index
// CHECK: ap.cmpi eq, %[[A:.*]],
// CHECK: scf.if
// CHECK: ap.cmpi eq, %[[B:.*]],
// CHECK: scf.if
func.func @multiple_ops(%a: !ap.int<4, 8>, %b: !ap.int<16, 32>) -> (index, index) {
  %x = ap.to_index %a : !ap.int<4, 8> -> index
  %y = ap.to_index %b : !ap.int<16, 32> -> index
  return %x, %y : index, index
}

// Value 0 in constraint set.
// CHECK-LABEL: func.func @zero_value
// CHECK: ap.constant 0
// CHECK: ap.cmpi eq
// CHECK: scf.if
// CHECK: arith.constant 0 : index
// CHECK: arith.constant 1 : index
func.func @zero_value(%n: !ap.int<0, 1>) -> index {
  %idx = ap.to_index %n : !ap.int<0, 1> -> index
  return %idx : index
}
