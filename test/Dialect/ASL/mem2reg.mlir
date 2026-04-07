// RUN: %asl-opt --mem2reg %s | FileCheck %s

// mem2reg promotes local variables to block arguments.
// CHECK-LABEL: asl.func @promote_simple
// CHECK-NOT: asl.local
// CHECK-NOT: asl.local.read
// CHECK-NOT: asl.local.write
// CHECK:   asl.return %arg0
asl.func @promote_simple(%val : !asl.bits<32>) -> !asl.bits<32> {
  %ref = asl.local : !asl.ref<!asl.bits<32>>
  asl.local.write %ref, %val : !asl.ref<!asl.bits<32>>, !asl.bits<32>
  %v = asl.local.read %ref : !asl.ref<!asl.bits<32>> -> !asl.bits<32>
  asl.return %v : !asl.bits<32>
}

// mem2reg introduces block arguments at merge points.
// CHECK-LABEL: asl.func @promote_branch
// CHECK-NOT: asl.local
// CHECK:   cf.cond_br %arg0, ^bb1, ^bb2
// CHECK: ^bb1:
// CHECK:   cf.br ^bb3(%arg2 :
// CHECK: ^bb2:
// CHECK:   cf.br ^bb3(%arg1 :
// CHECK: ^bb3(%[[V:.*]]: !asl.bits<32>):
// CHECK:   asl.return %[[V]]
asl.func @promote_branch(%cond : i1, %a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %ref = asl.local : !asl.ref<!asl.bits<32>>
  asl.local.write %ref, %a : !asl.ref<!asl.bits<32>>, !asl.bits<32>
  cf.cond_br %cond, ^then, ^else
^then:
  asl.local.write %ref, %b : !asl.ref<!asl.bits<32>>, !asl.bits<32>
  cf.br ^merge
^else:
  cf.br ^merge
^merge:
  %v = asl.local.read %ref : !asl.ref<!asl.bits<32>> -> !asl.bits<32>
  asl.return %v : !asl.bits<32>
}
