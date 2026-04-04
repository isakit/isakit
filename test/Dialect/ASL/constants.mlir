// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_constants
asl.func @test_constants() {
  // CHECK: asl.constant 42 : !asl.int
  %0 = asl.constant 42 : !asl.int
  // CHECK: asl.constant 255 : !asl.bits<8>
  %1 = asl.constant 255 : !asl.bits<8>
  // CHECK: asl.constant "hello" : !asl.string
  %2 = asl.constant "hello" : !asl.string
  // CHECK: asl.constant "3/2" : !asl.real
  %3 = asl.constant "3/2" : !asl.real
  // CHECK: asl.constant 0 : !asl.bits<32>
  %4 = asl.constant 0 : !asl.bits<32>
  // CHECK: asl.enum_constant "AccType_NORMAL" : !asl.enum<"AccType">
  %5 = asl.enum_constant "AccType_NORMAL" : !asl.enum<"AccType">
  asl.return
}
