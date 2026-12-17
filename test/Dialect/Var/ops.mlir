// RUN: isakit-opt %s | isakit-opt | FileCheck %s

// CHECK: var.global var @counter : !ap.int {
// CHECK-NEXT: %[[C:.*]] = ap.int.constant 0
// CHECK-NEXT: var.yield %[[C]] : !ap.int
var.global var @counter : !ap.int {
  %0 = ap.int.constant 0
  var.yield %0 : !ap.int
}

// CHECK: var.global private constant @limit : !ap.int
var.global private constant @limit : !ap.int {
  %0 = ap.int.constant 64
  var.yield %0 : !ap.int
}

// CHECK-LABEL: func.func @storage
func.func @storage(%x: !ap.int) -> !ap.int {
  // CHECK: %[[L:.*]] = var.local : !var.ref<!ap.int>
  %l = var.local : !var.ref<!ap.int>
  // CHECK: var.store %{{.*}}, %[[L]] : !var.ref<!ap.int>
  var.store %x, %l : !var.ref<!ap.int>
  // CHECK: %[[G:.*]] = var.global.ref @counter : !var.ref<!ap.int>
  %g = var.global.ref @counter : !var.ref<!ap.int>
  // CHECK: var.load %[[G]] : !var.ref<!ap.int>
  %v = var.load %g : !var.ref<!ap.int>
  %w = var.load %l : !var.ref<!ap.int>
  %s = ap.int.add %v, %w
  var.store %s, %g : !var.ref<!ap.int>
  return %s : !ap.int
}

// An initializer may branch, and its error paths may end in other
// terminators.
// CHECK: var.global let @mode : !ap.int {
// CHECK: cf.cond_br
// CHECK: var.yield
// CHECK: isa.unreachable
var.global config @flag : i1 {
  %0 = arith.constant false
  var.yield %0 : i1
}
var.global let @mode : !ap.int {
  %r = var.global.ref @flag : !var.ref<i1>
  %f = var.load %r : !var.ref<i1>
  cf.cond_br %f, ^a, ^b
^a:
  %0 = ap.int.constant 1
  var.yield %0 : !ap.int
^b:
  isa.unreachable "unsupported" UNR
}
