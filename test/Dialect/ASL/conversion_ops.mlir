// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_bits_int_conversions
asl.func @test_bits_int_conversions(%bv : !asl.bits<32>, %i : !asl.int) {
  // CHECK: asl.cvt_bits_uint %arg0 : !asl.bits<32> -> !asl.int
  %0 = asl.cvt_bits_uint %bv : !asl.bits<32> -> !asl.int
  // CHECK: asl.cvt_bits_sint %arg0 : !asl.bits<32> -> !asl.int
  %1 = asl.cvt_bits_sint %bv : !asl.bits<32> -> !asl.int
  // CHECK: asl.cvt_int_bits %arg1 : !asl.int -> !asl.bits<32>
  %2 = asl.cvt_int_bits %i : !asl.int -> !asl.bits<32>
  asl.return
}

// CHECK-LABEL: asl.func @test_width_changes
asl.func @test_width_changes(%narrow : !asl.bits<32>, %wide : !asl.bits<64>) {
  // CHECK: asl.zero_extend %arg0 : !asl.bits<32> -> !asl.bits<64>
  %0 = asl.zero_extend %narrow : !asl.bits<32> -> !asl.bits<64>
  // CHECK: asl.sign_extend %arg0 : !asl.bits<32> -> !asl.bits<64>
  %1 = asl.sign_extend %narrow : !asl.bits<32> -> !asl.bits<64>
  // CHECK: asl.truncate %arg1 : !asl.bits<64> -> !asl.bits<32>
  %2 = asl.truncate %wide : !asl.bits<64> -> !asl.bits<32>
  asl.return
}

// CHECK-LABEL: asl.func @test_real_conversions
asl.func @test_real_conversions(%i : !asl.int, %r : !asl.real) {
  // CHECK: asl.cvt_int_real %arg0 : !asl.int -> !asl.real
  %0 = asl.cvt_int_real %i : !asl.int -> !asl.real
  // CHECK: asl.round_down %arg1 : !asl.real -> !asl.int
  %1 = asl.round_down %r : !asl.real -> !asl.int
  // CHECK: asl.round_up %arg1 : !asl.real -> !asl.int
  %2 = asl.round_up %r : !asl.real -> !asl.int
  asl.return
}
