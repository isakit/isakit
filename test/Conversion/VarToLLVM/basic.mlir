// RUN: %sl-opt --var-to-llvm %s | FileCheck %s

// Global variable without initializer.
// CHECK: llvm.mlir.global external @counter() {addr_space = 0 : i32} : i32
var.global @counter : i32

// Global variable with constant initializer.
// CHECK: llvm.mlir.global external @flags(42 : i32) {addr_space = 0 : i32} : i32
var.global @flags : i32 = {
  %c = arith.constant 42 : i32
  var.yield %c : i32
}

// Global with i1 type.
// CHECK: llvm.mlir.global external @flag() {addr_space = 0 : i32} : i1
var.global @flag : i1

// Global with i64 type and initializer.
// CHECK: llvm.mlir.global external @big(1000000 : i64) {addr_space = 0 : i32} : i64
var.global @big : i64 = {
  %c = arith.constant 1000000 : i64
  var.yield %c : i64
}

// Private global preserves visibility.
// CHECK: llvm.mlir.global private @secret()
// CHECK-SAME: : i32
var.global private @secret : i32

// Global read becomes llvm.mlir.addressof + llvm.load.
// CHECK-LABEL: func.func @read_global
// CHECK: %[[ADDR:.*]] = llvm.mlir.addressof @counter : !llvm.ptr
// CHECK: %[[VAL:.*]] = llvm.load %[[ADDR]] : !llvm.ptr -> i32
// CHECK: return %[[VAL]]
func.func @read_global() -> i32 {
  %val = var.global.read @counter : i32
  return %val : i32
}

// Global write becomes llvm.mlir.addressof + llvm.store.
// CHECK-LABEL: func.func @write_global
// CHECK: %[[ADDR:.*]] = llvm.mlir.addressof @counter : !llvm.ptr
// CHECK: llvm.store %{{.*}}, %[[ADDR]] : i32, !llvm.ptr
func.func @write_global(%val: i32) {
  var.global.write @counter, %val : i32
  return
}

// Read-modify-write pattern on a global.
// CHECK-LABEL: func.func @increment_global
// CHECK: %[[ADDR1:.*]] = llvm.mlir.addressof @counter : !llvm.ptr
// CHECK: %[[OLD:.*]] = llvm.load %[[ADDR1]] : !llvm.ptr -> i32
// CHECK: %[[NEW:.*]] = arith.addi %[[OLD]], %{{.*}}
// CHECK: %[[ADDR2:.*]] = llvm.mlir.addressof @counter : !llvm.ptr
// CHECK: llvm.store %[[NEW]], %[[ADDR2]] : i32, !llvm.ptr
func.func @increment_global() {
  %val = var.global.read @counter : i32
  %one = arith.constant 1 : i32
  %new = arith.addi %val, %one : i32
  var.global.write @counter, %new : i32
  return
}

// Read from i1 global.
// CHECK-LABEL: func.func @read_i1_global
// CHECK: %[[ADDR:.*]] = llvm.mlir.addressof @flag : !llvm.ptr
// CHECK: %[[VAL:.*]] = llvm.load %[[ADDR]] : !llvm.ptr -> i1
func.func @read_i1_global() -> i1 {
  %val = var.global.read @flag : i1
  return %val : i1
}

// Multiple reads from different globals.
// CHECK-LABEL: func.func @read_two_globals
// CHECK-DAG: llvm.mlir.addressof @counter
// CHECK-DAG: llvm.mlir.addressof @big
func.func @read_two_globals() -> (i32, i64) {
  %a = var.global.read @counter : i32
  %b = var.global.read @big : i64
  return %a, %b : i32, i64
}

// Local variable without init becomes llvm.alloca.
// CHECK-LABEL: func.func @local_no_init
// CHECK: %[[ONE:.*]] = llvm.mlir.constant(1 : i64) : i64
// CHECK: %[[PTR:.*]] = llvm.alloca %[[ONE]] x i32 : (i64) -> !llvm.ptr
// CHECK: %[[LD:.*]] = llvm.load %[[PTR]] : !llvm.ptr -> i32
// CHECK: return %[[LD]]
func.func @local_no_init() -> i32 {
  %x = var.local "x" : !var.ref<i32>
  %val = var.local.read %x : !var.ref<i32> -> i32
  return %val : i32
}

// Local variable with init becomes llvm.alloca + llvm.store.
// CHECK-LABEL: func.func @local_with_init
// CHECK-SAME: (%[[ARG:.*]]: i32)
// CHECK: %[[ONE:.*]] = llvm.mlir.constant(1 : i64) : i64
// CHECK: %[[PTR:.*]] = llvm.alloca %[[ONE]] x i32 : (i64) -> !llvm.ptr
// CHECK: llvm.store %[[ARG]], %[[PTR]] : i32, !llvm.ptr
// CHECK: %[[LD:.*]] = llvm.load %[[PTR]] : !llvm.ptr -> i32
// CHECK: return %[[LD]]
func.func @local_with_init(%init: i32) -> i32 {
  %x = var.local "x" = %init : !var.ref<i32>
  %val = var.local.read %x : !var.ref<i32> -> i32
  return %val : i32
}

// Local write becomes llvm.store.
// CHECK-LABEL: func.func @local_write
// CHECK: %[[ONE:.*]] = llvm.mlir.constant(1 : i64) : i64
// CHECK: %[[PTR:.*]] = llvm.alloca %[[ONE]] x i32 : (i64) -> !llvm.ptr
// CHECK: llvm.store %{{.*}}, %[[PTR]] : i32, !llvm.ptr
func.func @local_write(%val: i32) {
  %x = var.local "x" : !var.ref<i32>
  var.local.write %x, %val : !var.ref<i32>, i32
  return
}

// Multiple locals in same function.
// CHECK-LABEL: func.func @multiple_locals
// CHECK: %[[ONE1:.*]] = llvm.mlir.constant(1 : i64) : i64
// CHECK: %[[A:.*]] = llvm.alloca %[[ONE1]] x i32 : (i64) -> !llvm.ptr
// CHECK: %[[ONE2:.*]] = llvm.mlir.constant(1 : i64) : i64
// CHECK: %[[B:.*]] = llvm.alloca %[[ONE2]] x i64 : (i64) -> !llvm.ptr
// CHECK: llvm.store %{{.*}}, %[[A]] : i32, !llvm.ptr
// CHECK: llvm.store %{{.*}}, %[[B]] : i64, !llvm.ptr
func.func @multiple_locals(%x: i32, %y: i64) {
  %a = var.local "a" : !var.ref<i32>
  %b = var.local "b" : !var.ref<i64>
  var.local.write %a, %x : !var.ref<i32>, i32
  var.local.write %b, %y : !var.ref<i64>, i64
  return
}

// Local read-modify-write.
// CHECK-LABEL: func.func @local_rmw
// CHECK: %[[ONE:.*]] = llvm.mlir.constant(1 : i64) : i64
// CHECK: %[[PTR:.*]] = llvm.alloca %[[ONE]] x i32 : (i64) -> !llvm.ptr
// CHECK: llvm.store %{{.*}}, %[[PTR]] : i32, !llvm.ptr
// CHECK: %[[OLD:.*]] = llvm.load %[[PTR]] : !llvm.ptr -> i32
// CHECK: %[[NEW:.*]] = arith.addi %[[OLD]], %{{.*}}
// CHECK: llvm.store %[[NEW]], %[[PTR]] : i32, !llvm.ptr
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
// CHECK: %[[ONE:.*]] = llvm.mlir.constant(1 : i64) : i64
// CHECK: %[[PTR:.*]] = llvm.alloca %[[ONE]] x i1 : (i64) -> !llvm.ptr
// CHECK: llvm.store %{{.*}}, %[[PTR]] : i1, !llvm.ptr
func.func @local_i1(%val: i1) {
  %x = var.local "x" : !var.ref<i1>
  var.local.write %x, %val : !var.ref<i1>, i1
  return
}

// Verify no var ops remain anywhere in the output.
// CHECK-NOT: var.global
// CHECK-NOT: var.local
// CHECK-NOT: var.yield
