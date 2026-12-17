// RUN: isakit-opt %s --mem2reg --canonicalize | FileCheck %s

// A local assigned on both sides of a branch becomes a block argument.
// CHECK-LABEL: func.func @branches
// CHECK-NOT: var.
// CHECK: %[[S:.*]] = ap.int.add
// CHECK: cf.br ^[[J:.*]](%[[S]] : !ap.int)
// CHECK: ^[[J]](%[[R:.*]]: !ap.int):
// CHECK-NEXT: return %[[R]]
func.func @branches(%c: i1, %a: !ap.int, %b: !ap.int) -> !ap.int {
  %l = var.local : !var.ref<!ap.int>
  cf.cond_br %c, ^t, ^f
^t:
  %s = ap.int.add %a, %b
  var.store %s, %l : !var.ref<!ap.int>
  cf.br ^j
^f:
  var.store %b, %l : !var.ref<!ap.int>
  cf.br ^j
^j:
  %r = var.load %l : !var.ref<!ap.int>
  return %r : !ap.int
}

// A record updated as a value folds to the stored field.
// CHECK-LABEL: func.func @record
// CHECK-SAME: (%[[A:.*]]: !ap.int, %[[B:.*]]: !ap.bits)
// CHECK-NEXT: return %[[B]]
func.func @record(%a: !ap.int, %b: !ap.bits) -> !ap.bits {
  %l = var.local : !var.ref<!hw.struct<x: !ap.int, y: !ap.bits>>
  %init = ap.bits.constant 0 : i4
  %s = hw.struct_create (%a, %init) : !hw.struct<x: !ap.int, y: !ap.bits>
  var.store %s, %l : !var.ref<!hw.struct<x: !ap.int, y: !ap.bits>>
  %old = var.load %l : !var.ref<!hw.struct<x: !ap.int, y: !ap.bits>>
  %new = hw.struct_inject %old["y"], %b : !hw.struct<x: !ap.int, y: !ap.bits>
  var.store %new, %l : !var.ref<!hw.struct<x: !ap.int, y: !ap.bits>>
  %v = var.load %l : !var.ref<!hw.struct<x: !ap.int, y: !ap.bits>>
  %r = hw.struct_extract %v["y"] : !hw.struct<x: !ap.int, y: !ap.bits>
  return %r : !ap.bits
}

// A load before any store reads an unspecified value.
// CHECK-LABEL: func.func @uninitialized
// CHECK: %[[P:.*]] = ub.poison : !ap.int
// CHECK: return %[[P]]
func.func @uninitialized() -> !ap.int {
  %l = var.local : !var.ref<!ap.int>
  %r = var.load %l : !var.ref<!ap.int>
  return %r : !ap.int
}
