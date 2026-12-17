// RUN: isakit-opt %s --inline | FileCheck %s

func.func private @double(%x: !ap.int) -> !ap.int {
  %r = ap.int.add %x, %x
  return %r : !ap.int
}

// The generic inliner leaves calls inside initializers alone.
// CHECK: var.global constant @four : !ap.int {
// CHECK: call @double
var.global constant @four : !ap.int {
  %0 = ap.int.constant 2
  %1 = func.call @double(%0) : (!ap.int) -> !ap.int
  var.yield %1 : !ap.int
}
