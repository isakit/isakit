// RUN: isakit-opt %s | isakit-opt | FileCheck %s

// CHECK-LABEL: func.func @dialects
// CHECK: comb.add
// CHECK: comb.extract
// CHECK: hw.struct_create
// CHECK: hw.struct_extract
// CHECK: cf.cond_br
// CHECK: scf.if
// CHECK: smt.bv.constant
// CHECK: ub.poison
func.func @dialects(%a: i8, %b: i8, %c: i1) -> i4 {
  %sum = comb.add %a, %b : i8
  %lo = comb.extract %sum from 0 : (i8) -> i4
  %s = hw.struct_create (%a, %lo) : !hw.struct<x: i8, y: i4>
  %y = hw.struct_extract %s["y"] : !hw.struct<x: i8, y: i4>
  cf.cond_br %c, ^bb1, ^bb2
^bb1:
  %r = scf.if %c -> i4 {
    scf.yield %y : i4
  } else {
    scf.yield %lo : i4
  }
  %bv = smt.bv.constant #smt.bv<5> : !smt.bv<4>
  return %r : i4
^bb2:
  %p = ub.poison : i4
  return %p : i4
}
