// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: func.func @AddWithCarry_32
func.func @AddWithCarry_32(%x : i32, %y : i32,
                           %carry_in : i1)
    -> (i32, i4) {
  // CHECK: asl.cvt_bits_uint
  %ux = asl.cvt_bits_uint %x : i32 -> !asl.int
  %uy = asl.cvt_bits_uint %y : i32 -> !asl.int
  %uc = asl.cvt_bits_uint %carry_in : i1 -> !asl.int
  %s1 = asl.add_int %ux, %uy : !asl.int
  %unsigned_sum = asl.add_int %s1, %uc : !asl.int
  // CHECK: asl.cvt_int_bits
  %result = asl.cvt_int_bits %unsigned_sum : !asl.int -> i32
  %c31 = asl.const.int 31
  %n_flag = asl.get_bit %result, %c31 : i32 -> i1
  %zeros32 = arith.constant 0 : i32
  %is_zero = asl.eq_bits %result, %zeros32 : i32
  %bv1 = arith.constant 1 : i1
  %bv0 = arith.constant 0 : i1
  %z_flag = scf.if %is_zero -> (i1) {
    scf.yield %bv1 : i1
  } else {
    scf.yield %bv0 : i1
  }
  %nz = asl.concat %n_flag, %z_flag : i1, i1 -> i2
  %zeros2 = arith.constant 0 : i2
  %nzcv = asl.concat %nz, %zeros2 : i2, i2 -> i4
  // CHECK: return
  return %result, %nzcv : i32, i4
}

// CHECK-LABEL: func.func @test_call
func.func @test_call(%x : i32, %y : i32, %c : i1) -> i32 {
  // CHECK: call @AddWithCarry_32(%arg0, %arg1, %arg2)
  // CHECK-SAME: (i32, i32, i1) -> (i32, i4)
  %r:2 = call @AddWithCarry_32(%x, %y, %c) : (i32, i32, i1) -> (i32, i4)
  return %r#0 : i32
}

// CHECK-LABEL: func.func private @IsZero
// CHECK-SAME: attributes
func.func private @IsZero(%x : i32) -> i1 attributes {is_builtin}
