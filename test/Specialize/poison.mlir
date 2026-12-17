// RUN: not isakit-run %s 2>&1 | FileCheck %s
// RUN: isakit-opt %s --canonicalize | not isakit-run - 2>&1 | FileCheck %s

// Poison absorbs a conjunction even when the other operand is false, as the
// upstream folds treat it, so canonicalization does not change the outcome.
// CHECK: internal error: unspecified value observed by a print
func.func @f(%c: i1) -> i1 {
  %p = ub.poison : i1
  %r = arith.andi %c, %p : i1
  return %r : i1
}

func.func @main() -> !ap.int {
  %false = arith.constant false
  %r = func.call @f(%false) : (i1) -> i1
  isa.print newline(%r : i1)
  %zero = ap.int.constant 0
  return %zero : !ap.int
}
