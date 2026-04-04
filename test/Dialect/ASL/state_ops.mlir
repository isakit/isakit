// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_read_write_reg
asl.func @test_read_write_reg(%n : !asl.int, %val : !asl.bits<64>) {
  // CHECK: asl.read_reg "X"(%arg0) : (!asl.int) -> !asl.bits<64>
  %v = asl.read_reg "X"(%n) : (!asl.int) -> !asl.bits<64>
  // CHECK: asl.write_reg X(%arg0), %arg1 : (!asl.int), !asl.bits<64>
  asl.write_reg "X"(%n), %val : (!asl.int), !asl.bits<64>
  asl.return
}

// CHECK-LABEL: asl.func @test_read_write_mem
asl.func @test_read_write_mem(%addr : !asl.bits<64>, %size : !asl.int, %val : !asl.bits<32>) {
  // CHECK: asl.read_mem %arg0, %arg1 : !asl.bits<64>, !asl.int -> !asl.bits<32>
  %v = asl.read_mem %addr, %size : !asl.bits<64>, !asl.int -> !asl.bits<32>
  // CHECK: asl.write_mem %arg0, %arg1, %arg2 : !asl.bits<64>, !asl.int, !asl.bits<32>
  asl.write_mem %addr, %size, %val : !asl.bits<64>, !asl.int, !asl.bits<32>
  asl.return
}

// CHECK-LABEL: asl.func @test_globals
asl.func @test_globals(%v : !asl.bits<32>) {
  // CHECK: asl.read_global "PSTATE" : !asl.bits<32>
  %pstate = asl.read_global "PSTATE" : !asl.bits<32>
  // CHECK: asl.write_global "PSTATE", %arg0 : !asl.bits<32>
  asl.write_global "PSTATE", %v : !asl.bits<32>
  asl.return
}
