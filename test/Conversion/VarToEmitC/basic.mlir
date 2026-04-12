// RUN: %sl-opt --var-to-emitc %s | FileCheck %s

// Global variable without initializer.
// CHECK: emitc.global @counter : i32
var.global @counter : i32

// Global variable with constant initializer.
// CHECK: emitc.global @flags : i32 = 42
var.global @flags : i32 = {
  %c = arith.constant 42 : i32
  var.yield %c : i32
}

// Global with i1 type.
// CHECK: emitc.global @flag : i1
var.global @flag : i1

// Global with i64 type and initializer.
// CHECK: emitc.global @big : i64 = 1000000
var.global @big : i64 = {
  %c = arith.constant 1000000 : i64
  var.yield %c : i64
}

// Private global preserves visibility.
// CHECK: emitc.global @secret : i32 {sym_visibility = "private"}
var.global private @secret : i32

// Global read becomes emitc.get_global + emitc.load.
// CHECK-LABEL: func.func @read_global
// CHECK: %[[LV:.*]] = emitc.get_global @counter : !emitc.lvalue<i32>
// CHECK: %[[VAL:.*]] = emitc.load %[[LV]] : <i32>
// CHECK: return %[[VAL]]
func.func @read_global() -> i32 {
  %val = var.global.read @counter : i32
  return %val : i32
}

// Global write becomes emitc.get_global + emitc.assign.
// CHECK-LABEL: func.func @write_global
// CHECK: %[[LV:.*]] = emitc.get_global @counter : !emitc.lvalue<i32>
// CHECK: emitc.assign %{{.*}} : i32 to %[[LV]] : <i32>
func.func @write_global(%val: i32) {
  var.global.write @counter, %val : i32
  return
}

// Read-modify-write pattern on a global.
// CHECK-LABEL: func.func @increment_global
// CHECK: %[[LV1:.*]] = emitc.get_global @counter : !emitc.lvalue<i32>
// CHECK: %[[OLD:.*]] = emitc.load %[[LV1]] : <i32>
// CHECK: %[[NEW:.*]] = arith.addi %[[OLD]], %{{.*}}
// CHECK: %[[LV2:.*]] = emitc.get_global @counter : !emitc.lvalue<i32>
// CHECK: emitc.assign %[[NEW]] : i32 to %[[LV2]] : <i32>
func.func @increment_global() {
  %val = var.global.read @counter : i32
  %one = arith.constant 1 : i32
  %new = arith.addi %val, %one : i32
  var.global.write @counter, %new : i32
  return
}

// Read from i1 global.
// CHECK-LABEL: func.func @read_i1_global
// CHECK: %[[LV:.*]] = emitc.get_global @flag : !emitc.lvalue<i1>
// CHECK: %[[VAL:.*]] = emitc.load %[[LV]] : <i1>
func.func @read_i1_global() -> i1 {
  %val = var.global.read @flag : i1
  return %val : i1
}

// Multiple reads from different globals.
// CHECK-LABEL: func.func @read_two_globals
// CHECK-DAG: emitc.get_global @counter
// CHECK-DAG: emitc.get_global @big
func.func @read_two_globals() -> (i32, i64) {
  %a = var.global.read @counter : i32
  %b = var.global.read @big : i64
  return %a, %b : i32, i64
}

// Local variable without init becomes emitc.variable.
// CHECK-LABEL: func.func @local_no_init
// CHECK: %[[V:.*]] = "emitc.variable"() <{value = 0 : i32}> : () -> !emitc.lvalue<i32>
// CHECK: %[[LD:.*]] = emitc.load %[[V]] : <i32>
// CHECK: return %[[LD]]
func.func @local_no_init() -> i32 {
  %x = var.local "x" : !var.ref<i32>
  %val = var.local.read %x : !var.ref<i32> -> i32
  return %val : i32
}

// Local variable with init becomes emitc.variable + emitc.assign.
// CHECK-LABEL: func.func @local_with_init
// CHECK-SAME: (%[[ARG:.*]]: i32)
// CHECK: %[[V:.*]] = "emitc.variable"() <{value = 0 : i32}> : () -> !emitc.lvalue<i32>
// CHECK: emitc.assign %[[ARG]] : i32 to %[[V]] : <i32>
// CHECK: %[[LD:.*]] = emitc.load %[[V]] : <i32>
// CHECK: return %[[LD]]
func.func @local_with_init(%init: i32) -> i32 {
  %x = var.local "x" = %init : !var.ref<i32>
  %val = var.local.read %x : !var.ref<i32> -> i32
  return %val : i32
}

// Local write becomes emitc.assign.
// CHECK-LABEL: func.func @local_write
// CHECK: %[[V:.*]] = "emitc.variable"()
// CHECK: emitc.assign %{{.*}} : i32 to %[[V]] : <i32>
func.func @local_write(%val: i32) {
  %x = var.local "x" : !var.ref<i32>
  var.local.write %x, %val : !var.ref<i32>, i32
  return
}

// Multiple locals in same function.
// CHECK-LABEL: func.func @multiple_locals
// CHECK: %[[A:.*]] = "emitc.variable"() <{value = 0 : i32}> : () -> !emitc.lvalue<i32>
// CHECK: %[[B:.*]] = "emitc.variable"() <{value = 0 : i64}> : () -> !emitc.lvalue<i64>
// CHECK: emitc.assign %{{.*}} : i32 to %[[A]] : <i32>
// CHECK: emitc.assign %{{.*}} : i64 to %[[B]] : <i64>
func.func @multiple_locals(%x: i32, %y: i64) {
  %a = var.local "a" : !var.ref<i32>
  %b = var.local "b" : !var.ref<i64>
  var.local.write %a, %x : !var.ref<i32>, i32
  var.local.write %b, %y : !var.ref<i64>, i64
  return
}

// Local read-modify-write.
// CHECK-LABEL: func.func @local_rmw
// CHECK: %[[V:.*]] = "emitc.variable"() <{value = 0 : i32}> : () -> !emitc.lvalue<i32>
// CHECK: emitc.assign %{{.*}} : i32 to %[[V]] : <i32>
// CHECK: %[[OLD:.*]] = emitc.load %[[V]] : <i32>
// CHECK: %[[NEW:.*]] = arith.addi %[[OLD]], %{{.*}}
// CHECK: emitc.assign %[[NEW]] : i32 to %[[V]] : <i32>
func.func @local_rmw(%init: i32) {
  %x = var.local "x" = %init : !var.ref<i32>
  %val = var.local.read %x : !var.ref<i32> -> i32
  %one = arith.constant 1 : i32
  %new = arith.addi %val, %one : i32
  var.local.write %x, %new : !var.ref<i32>, i32
  return
}

// i1 local.
// CHECK-LABEL: func.func @local_i1
// CHECK: %[[V:.*]] = "emitc.variable"() <{value = false}> : () -> !emitc.lvalue<i1>
// CHECK: emitc.assign %{{.*}} : i1 to %[[V]] : <i1>
func.func @local_i1(%val: i1) {
  %x = var.local "x" : !var.ref<i1>
  var.local.write %x, %val : !var.ref<i1>, i1
  return
}

// Verify no var ops remain anywhere in the output.
// CHECK-NOT: var.global
// CHECK-NOT: var.local
// CHECK-NOT: var.yield
