// RUN: %sl-opt --mem2reg %s | FileCheck %s

// CHECK-LABEL: func.func @simple_promotion
// CHECK-SAME: (%[[A:.*]]: i32)
// CHECK-NEXT: return %[[A]] : i32
func.func @simple_promotion(%a: i32) -> i32 {
  %x = var.local "x" = %a : !var.ref<i32>
  %v = var.local.read %x : !var.ref<i32> -> i32
  return %v : i32
}

// CHECK-LABEL: func.func @write_then_read
// CHECK-SAME: (%[[A:.*]]: i32, %[[B:.*]]: i32)
// CHECK-NEXT: return %[[B]] : i32
func.func @write_then_read(%a: i32, %b: i32) -> i32 {
  %x = var.local "x" = %a : !var.ref<i32>
  var.local.write %x, %b : !var.ref<i32>, i32
  %v = var.local.read %x : !var.ref<i32> -> i32
  return %v : i32
}

// CHECK-LABEL: func.func @diamond
// CHECK-SAME: (%[[COND:.*]]: i1, %[[A:.*]]: i32, %[[B:.*]]: i32)
// CHECK: cf.cond_br %[[COND]], ^[[THEN:.*]], ^[[ELSE:.*]]
// CHECK: ^[[THEN]]:
// CHECK: cf.br ^[[MERGE:.*]](%[[B]] : i32)
// CHECK: ^[[ELSE]]:
// CHECK: cf.br ^[[MERGE]](%[[A]] : i32)
// CHECK: ^[[MERGE]](%[[R:.*]]: i32):
// CHECK: return %[[R]] : i32
func.func @diamond(%cond: i1, %a: i32, %b: i32) -> i32 {
  %x = var.local "x" = %a : !var.ref<i32>
  cf.cond_br %cond, ^then, ^else
^then:
  var.local.write %x, %b : !var.ref<i32>, i32
  cf.br ^merge
^else:
  cf.br ^merge
^merge:
  %result = var.local.read %x : !var.ref<i32> -> i32
  return %result : i32
}
