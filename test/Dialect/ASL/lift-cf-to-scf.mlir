// RUN: %asl-opt --lift-cf-to-scf %s | FileCheck %s

// An if/else branch pattern is raised to scf.if.
// CHECK-LABEL: func.func @if_else
// CHECK-NOT: cf.cond_br
// CHECK:   scf.if %arg0
// CHECK:     call @A
// CHECK:   } else {
// CHECK:     call @B
func.func @A() { return }
func.func @B() { return }
func.func @if_else(%cond : i1) {
  cf.cond_br %cond, ^then, ^else
^then:
  call @A() : () -> ()
  cf.br ^merge
^else:
  call @B() : () -> ()
  cf.br ^merge
^merge:
  return
}

// A loop pattern (header/body/exit) is raised to scf.while.
// CHECK-LABEL: func.func @loop
// CHECK-NOT: cf.br
// CHECK:   scf.while
// CHECK:   scf.condition
func.func @loop(%n : !asl.int) -> !asl.int {
  %c0 = asl.const.int 0
  %c1 = asl.const.int 1
  cf.br ^header(%c0, %c0 : !asl.int, !asl.int)
^header(%i: !asl.int, %acc: !asl.int):
  %cond = asl.lt_int %i, %n : !asl.int
  cf.cond_br %cond, ^body, ^exit
^body:
  %new_acc = asl.add_int %acc, %i : !asl.int
  %next = asl.add_int %i, %c1 : !asl.int
  cf.br ^header(%next, %new_acc : !asl.int, !asl.int)
^exit:
  return %acc : !asl.int
}
