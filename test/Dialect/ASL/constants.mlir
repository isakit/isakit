// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_int_constant
asl.func @test_int_constant() {
  // CHECK: asl.const.int 42
  %0 = asl.const.int 42
  // CHECK: asl.const.int -1
  %1 = asl.const.int -1
  asl.return
}

// CHECK-LABEL: asl.func @test_bits_constant
asl.func @test_bits_constant() {
  // CHECK: asl.const.bits 255 : !asl.bits<8>
  %0 = asl.const.bits 255 : !asl.bits<8>
  // CHECK: asl.const.bits 0 : !asl.bits<32>
  %1 = asl.const.bits 0 : !asl.bits<32>
  asl.return
}

// CHECK-LABEL: asl.func @test_string_constant
asl.func @test_string_constant() {
  // CHECK: asl.const.string "hello"
  %0 = asl.const.string "hello"
  asl.return
}

// CHECK-LABEL: asl.func @test_real_constant
asl.func @test_real_constant() {
  // CHECK: asl.const.real 3 / 2
  %0 = asl.const.real 3 / 2
  // CHECK: asl.const.real 7
  %1 = asl.const.real 7
  // CHECK: asl.const.real -5 / 3
  %2 = asl.const.real -5 / 3
  // Normalization: 2/4 reduces to 1/2.
  // CHECK: asl.const.real 1 / 2
  %3 = asl.const.real 2 / 4
  asl.return
}

// CHECK-LABEL: asl.func @test_enum_constant
asl.func @test_enum_constant() {
  // CHECK: asl.enum_constant "AccType_NORMAL" : !asl.enum<"AccType">
  %0 = asl.enum_constant "AccType_NORMAL" : !asl.enum<"AccType">
  asl.return
}
