// RUN: isakit-opt %s --mem2reg | FileCheck %s

func.func private @g()

// A local merged across an invoke edge is forwarded through the operands of
// the invoke, not added to the call.
// CHECK-LABEL: func.func @merge
// CHECK-NOT: var.
// CHECK: isa.invoke @g() to ^[[J:[a-z0-9]+]](%{{.*}} : !ap.int) unwind
// CHECK: ^[[J]](%[[R:.*]]: !ap.int):
// CHECK-NEXT: return %[[R]]
func.func @merge(%c: i1, %a: !ap.int, %b: !ap.int) -> !ap.int {
  %l = var.local : !var.ref<!ap.int>
  var.store %a, %l : !var.ref<!ap.int>
  cf.cond_br %c, ^call, ^other
^call:
  isa.invoke @g() to ^join unwind ^handler : () -> ()
^other:
  var.store %b, %l : !var.ref<!ap.int>
  cf.br ^join
^join:
  %r = var.load %l : !var.ref<!ap.int>
  return %r : !ap.int
^handler(%e: !isa.exception):
  %h = var.load %l : !var.ref<!ap.int>
  return %h : !ap.int
}
