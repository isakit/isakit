// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: func.func @test_int_constant
func.func @test_int_constant() {
  // CHECK: asl.const.int 42
  %0 = asl.const.int 42
  // CHECK: asl.const.int -1
  %1 = asl.const.int -1
  return
}

// CHECK-LABEL: func.func @test_bits_constant
func.func @test_bits_constant() {
  // CHECK: arith.constant -1 : i8
  %0 = arith.constant -1 : i8
  // CHECK: arith.constant 0 : i32
  %1 = arith.constant 0 : i32
  return
}

// CHECK-LABEL: func.func @test_string_constant
func.func @test_string_constant() {
  // CHECK: asl.const.string "hello"
  %0 = asl.const.string "hello"
  return
}

// CHECK-LABEL: func.func @test_real_constant
func.func @test_real_constant() {
  // CHECK: asl.const.real 3 / 2
  %0 = asl.const.real 3 / 2
  // CHECK: asl.const.real 7
  %1 = asl.const.real 7
  // CHECK: asl.const.real -5 / 3
  %2 = asl.const.real -5 / 3
  // Normalization: 2/4 reduces to 1/2.
  // CHECK: asl.const.real 1 / 2
  %3 = asl.const.real 2 / 4
  return
}

// CHECK-LABEL: func.func @test_enum_constant
func.func @test_enum_constant() {
  // CHECK: asl.enum_constant "AccType_NORMAL" : !asl.enum<"AccType">
  %0 = asl.enum_constant "AccType_NORMAL" : !asl.enum<"AccType">
  return
}
