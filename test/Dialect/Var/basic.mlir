// RUN: %sl-opt %s --verify-diagnostics | %sl-opt | FileCheck %s

// CHECK-LABEL: func.func @local_no_init
func.func @local_no_init() {
  // CHECK: %[[X:.+]] = var.local "x" : !var.ref<i32>
  %x = var.local "x" : !var.ref<i32>
  return
}

// CHECK-LABEL: func.func @local_with_init
func.func @local_with_init(%arg0: i32) {
  // CHECK: %[[Y:.+]] = var.local "y" = %arg0 : !var.ref<i32>
  %y = var.local "y" = %arg0 : !var.ref<i32>
  return
}

// CHECK-LABEL: func.func @local_read
func.func @local_read(%arg0: i32) -> i32 {
  // CHECK: %[[X:.+]] = var.local "x" = %arg0 : !var.ref<i32>
  // CHECK: %[[V:.+]] = var.local.read %[[X]] : !var.ref<i32> -> i32
  %x = var.local "x" = %arg0 : !var.ref<i32>
  %v = var.local.read %x : !var.ref<i32> -> i32
  return %v : i32
}

// CHECK-LABEL: func.func @local_write
func.func @local_write(%arg0: i32, %arg1: i32) {
  // CHECK: %[[X:.+]] = var.local "x" = %arg0 : !var.ref<i32>
  // CHECK: var.local.write %[[X]], %arg1 : !var.ref<i32>, i32
  %x = var.local "x" = %arg0 : !var.ref<i32>
  var.local.write %x, %arg1 : !var.ref<i32>, i32
  return
}

// CHECK-LABEL: func.func @local_read_write
func.func @local_read_write(%arg0: i32, %arg1: i32) -> i32 {
  %x = var.local "x" = %arg0 : !var.ref<i32>
  var.local.write %x, %arg1 : !var.ref<i32>, i32
  // CHECK: var.local.read
  %v = var.local.read %x : !var.ref<i32> -> i32
  return %v : i32
}

// CHECK: var.global @counter : i32
var.global @counter : i32

// CHECK: var.global private @hidden : i32
var.global private @hidden : i32

// CHECK: var.global @config : i64 = {
// CHECK:   %[[C:.+]] = arith.constant 42 : i64
// CHECK:   var.yield %[[C]] : i64
// CHECK: }
var.global @config : i64 = {
  %c = arith.constant 42 : i64
  var.yield %c : i64
}

// CHECK-LABEL: func.func @global_read
func.func @global_read() -> i32 {
  // CHECK: %[[V:.+]] = var.global.read @counter : i32
  %v = var.global.read @counter : i32
  return %v : i32
}

// CHECK-LABEL: func.func @global_write
func.func @global_write(%arg0: i32) {
  // CHECK: var.global.write @counter, %arg0 : i32
  var.global.write @counter, %arg0 : i32
  return
}

// CHECK-LABEL: func.func @global_read_write
func.func @global_read_write(%arg0: i32) -> i32 {
  // CHECK: var.global.write @counter, %arg0 : i32
  var.global.write @counter, %arg0 : i32
  // CHECK: %[[V:.+]] = var.global.read @counter : i32
  %v = var.global.read @counter : i32
  return %v : i32
}
