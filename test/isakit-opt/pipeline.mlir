// RUN: isakit-opt %s --lift-cf-to-scf --canonicalize | FileCheck %s --check-prefix=LIFT
// RUN: isakit-opt %s --canonicalize --convert-comb-to-smt | FileCheck %s --check-prefix=SMT

// LIFT-LABEL: func.func @select(%arg0: i8, %arg1: i8, %arg2: i1)
// LIFT-NOT: cf.cond_br
// LIFT: scf.if %arg2
// LIFT-NEXT: comb.add %arg0, %arg1
// LIFT: return
// SMT-LABEL: func.func @select
// SMT: smt.bv.add
func.func @select(%a: i8, %b: i8, %c: i1) -> i8 {
  %hi = comb.extract %a from 4 : (i8) -> i4
  %lo = comb.extract %a from 0 : (i8) -> i4
  %whole = comb.concat %hi, %lo : i4, i4
  cf.cond_br %c, ^bb1, ^bb2
^bb1:
  %sum = comb.add %whole, %b : i8
  cf.br ^bb3(%sum : i8)
^bb2:
  cf.br ^bb3(%b : i8)
^bb3(%r: i8):
  return %r : i8
}
