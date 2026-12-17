// RUN: isakit-opt %s --canonicalize="region-simplify=aggressive" | FileCheck %s

func.func private @f() -> !ap.int

// Merging a loop block into the normal successor gives it a second
// predecessor, which it dominates, so the results remain available.
// CHECK-LABEL: func.func @merged
// CHECK: isa.invoke @f()
func.func @merged(%c: i1, %k: !ap.int) {
  %r = isa.invoke @f() to ^n unwind ^h : () -> !ap.int
^n:
  isa.print (%k : !ap.int)
  cf.br ^s
^s:
  isa.print (%r : !ap.int)
  cf.cond_br %c, ^m, ^x
^m:
  isa.print (%k : !ap.int)
  cf.br ^s
^x:
  return
^h(%e: !isa.exception):
  isa.throw %e
}
