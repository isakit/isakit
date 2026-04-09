// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: func.func @test_bits_int_conversions
func.func @test_bits_int_conversions(%bv : i32, %i : !asl.int) {
  // CHECK: asl.cvt_bits_uint %arg0 : i32 -> !asl.int
  %0 = asl.cvt_bits_uint %bv : i32 -> !asl.int
  // CHECK: asl.cvt_bits_sint %arg0 : i32 -> !asl.int
  %1 = asl.cvt_bits_sint %bv : i32 -> !asl.int
  // CHECK: asl.cvt_int_bits %arg1 : !asl.int -> i32
  %2 = asl.cvt_int_bits %i : !asl.int -> i32
  return
}

// CHECK-LABEL: func.func @test_width_changes
func.func @test_width_changes(%narrow : i32, %wide : i64) {
  // CHECK: asl.zero_extend %arg0 : i32 -> i64
  %0 = asl.zero_extend %narrow : i32 -> i64
  // CHECK: asl.sign_extend %arg0 : i32 -> i64
  %1 = asl.sign_extend %narrow : i32 -> i64
  // CHECK: asl.truncate %arg1 : i64 -> i32
  %2 = asl.truncate %wide : i64 -> i32
  return
}

// CHECK-LABEL: func.func @test_real_conversions
func.func @test_real_conversions(%i : !asl.int, %r : !asl.real) {
  // CHECK: asl.cvt_int_real %arg0 : !asl.int -> !asl.real
  %0 = asl.cvt_int_real %i : !asl.int -> !asl.real
  // CHECK: asl.round_down %arg1 : !asl.real -> !asl.int
  %1 = asl.round_down %r : !asl.real -> !asl.int
  // CHECK: asl.round_up %arg1 : !asl.real -> !asl.int
  %2 = asl.round_up %r : !asl.real -> !asl.int
  return
}
