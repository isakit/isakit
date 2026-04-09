// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: func.func @test_read_write_reg
func.func @test_read_write_reg(%n : !asl.int, %val : i64) {
  // CHECK: asl.read_reg "X"(%arg0) : (!asl.int) -> i64
  %v = asl.read_reg "X"(%n) : (!asl.int) -> i64
  // CHECK: asl.write_reg X(%arg0), %arg1 : (!asl.int), i64
  asl.write_reg "X"(%n), %val : (!asl.int), i64
  return
}

// CHECK-LABEL: func.func @test_read_write_mem
func.func @test_read_write_mem(%addr : i64, %size : !asl.int, %val : i32) {
  // CHECK: asl.read_mem %arg0, %arg1 : i64, !asl.int -> i32
  %v = asl.read_mem %addr, %size : i64, !asl.int -> i32
  // CHECK: asl.write_mem %arg0, %arg1, %arg2 : i64, !asl.int, i32
  asl.write_mem %addr, %size, %val : i64, !asl.int, i32
  return
}

// CHECK-LABEL: func.func @test_globals
func.func @test_globals(%v : i32) {
  // CHECK: asl.read_global "PSTATE" : i32
  %pstate = asl.read_global "PSTATE" : i32
  // CHECK: asl.write_global "PSTATE", %arg0 : i32
  asl.write_global "PSTATE", %v : i32
  return
}
