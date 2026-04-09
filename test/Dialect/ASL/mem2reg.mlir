// RUN: %asl-opt --mem2reg %s | FileCheck %s

// mem2reg promotes local variables to block arguments.
// CHECK-LABEL: func.func @promote_simple
// CHECK-NOT: asl.local
// CHECK-NOT: asl.local.read
// CHECK-NOT: asl.local.write
// CHECK:   return %arg0
func.func @promote_simple(%val : i32) -> i32 {
  %ref = asl.local : !asl.ref<i32>
  asl.local.write %ref, %val : !asl.ref<i32>, i32
  %v = asl.local.read %ref : !asl.ref<i32> -> i32
  return %v : i32
}

// mem2reg introduces block arguments at merge points.
// CHECK-LABEL: func.func @promote_branch
// CHECK-NOT: asl.local
// CHECK:   cf.cond_br %arg0, ^bb1, ^bb2
// CHECK: ^bb1:
// CHECK:   cf.br ^bb3(%arg2 :
// CHECK: ^bb2:
// CHECK:   cf.br ^bb3(%arg1 :
// CHECK: ^bb3(%[[V:.*]]: i32):
// CHECK:   return %[[V]]
func.func @promote_branch(%cond : i1, %a : i32, %b : i32) -> i32 {
  %ref = asl.local : !asl.ref<i32>
  asl.local.write %ref, %a : !asl.ref<i32>, i32
  cf.cond_br %cond, ^then, ^else
^then:
  asl.local.write %ref, %b : !asl.ref<i32>, i32
  cf.br ^merge
^else:
  cf.br ^merge
^merge:
  %v = asl.local.read %ref : !asl.ref<i32> -> i32
  return %v : i32
}
