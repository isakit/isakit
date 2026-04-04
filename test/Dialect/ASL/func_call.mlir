// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @AddWithCarry_32
asl.func @AddWithCarry_32(%x : !asl.bits<32>, %y : !asl.bits<32>,
                           %carry_in : !asl.bits<1>)
    -> (!asl.bits<32>, !asl.bits<4>) {
  // CHECK: asl.cvt_bits_uint
  %ux = asl.cvt_bits_uint %x : !asl.bits<32> -> !asl.int
  %uy = asl.cvt_bits_uint %y : !asl.bits<32> -> !asl.int
  %uc = asl.cvt_bits_uint %carry_in : !asl.bits<1> -> !asl.int
  %s1 = asl.add_int %ux, %uy : !asl.int
  %unsigned_sum = asl.add_int %s1, %uc : !asl.int
  // CHECK: asl.cvt_int_bits
  %result = asl.cvt_int_bits %unsigned_sum : !asl.int -> !asl.bits<32>
  %c31 = asl.constant 31 : !asl.int
  %n_flag = asl.get_bit %result, %c31 : !asl.bits<32> -> !asl.bits<1>
  %zeros32 = asl.constant 0 : !asl.bits<32>
  %is_zero = asl.eq_bits %result, %zeros32 : !asl.bits<32>
  %bv1 = asl.constant 1 : !asl.bits<1>
  %bv0 = asl.constant 0 : !asl.bits<1>
  %z_flag = asl.if %is_zero -> (!asl.bits<1>) {
    asl.yield %bv1 : !asl.bits<1>
  } else {
    asl.yield %bv0 : !asl.bits<1>
  }
  %nz = asl.concat %n_flag, %z_flag : !asl.bits<1>, !asl.bits<1> -> !asl.bits<2>
  %zeros2 = asl.constant 0 : !asl.bits<2>
  %nzcv = asl.concat %nz, %zeros2 : !asl.bits<2>, !asl.bits<2> -> !asl.bits<4>
  // CHECK: asl.return
  asl.return %result, %nzcv : !asl.bits<32>, !asl.bits<4>
}

// CHECK-LABEL: asl.func @test_call
asl.func @test_call(%x : !asl.bits<32>, %y : !asl.bits<32>, %c : !asl.bits<1>) -> !asl.bits<32> {
  // CHECK: asl.call @AddWithCarry_32(%arg0, %arg1, %arg2)
  // CHECK-SAME: (!asl.bits<32>, !asl.bits<32>, !asl.bits<1>) -> (!asl.bits<32>, !asl.bits<4>)
  %r:2 = asl.call @AddWithCarry_32(%x, %y, %c) : (!asl.bits<32>, !asl.bits<32>, !asl.bits<1>) -> (!asl.bits<32>, !asl.bits<4>)
  asl.return %r#0 : !asl.bits<32>
}

// CHECK-LABEL: asl.func private @IsZero
// CHECK-SAME: attributes
asl.func private @IsZero(%x : !asl.bits<32>) -> i1 attributes {is_builtin}
