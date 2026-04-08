// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: func.func @test_dyn_construct
func.func @test_dyn_construct(%w : !asl.int) {
  // CHECK: asl.zeros.dyn %arg0
  %0 = asl.zeros.dyn %w
  // CHECK: asl.ones.dyn %arg0
  %1 = asl.ones.dyn %w
  // CHECK: asl.cvt_int_bits.dyn %arg0, %arg0
  %2 = asl.cvt_int_bits.dyn %w, %w
  return
}

// CHECK-LABEL: func.func @test_dyn_extend
func.func @test_dyn_extend(%x : !asl.bits<32>, %w : !asl.int) {
  // CHECK: asl.zero_extend.dyn %arg0, %arg1 : !asl.bits<32>
  %0 = asl.zero_extend.dyn %x, %w : !asl.bits<32>
  // CHECK: asl.sign_extend.dyn %arg0, %arg1 : !asl.bits<32>
  %1 = asl.sign_extend.dyn %x, %w : !asl.bits<32>
  // CHECK: asl.replicate.dyn %arg0, %arg1 : !asl.bits<32>
  %2 = asl.replicate.dyn %x, %w : !asl.bits<32>
  return
}

// CHECK-LABEL: func.func @test_dyn_slice
func.func @test_dyn_slice(%x : !asl.bits<64>, %lo : !asl.int, %w : !asl.int) {
  // CHECK: asl.slice.dyn %arg0, %arg1, %arg2 : !asl.bits<64>
  %0 = asl.slice.dyn %x, %lo, %w : !asl.bits<64>
  return
}

// CHECK-LABEL: func.func @test_dyn_convert
func.func @test_dyn_convert(%x : !asl.bits<32>, %d : !asl.bits.dyn) {
  // CHECK: asl.bits.to_dyn %arg0 : !asl.bits<32>
  %0 = asl.bits.to_dyn %x : !asl.bits<32>
  // CHECK: asl.bits.from_dyn %arg1 : !asl.bits.dyn -> !asl.bits<32>
  %1 = asl.bits.from_dyn %d : !asl.bits.dyn -> !asl.bits<32>
  // CHECK: asl.bits.width %arg1
  %2 = asl.bits.width %d
  return
}

// CHECK-LABEL: func.func @test_dyn_arithmetic
// Existing bitvector ops accept !asl.bits.dyn operands.
func.func @test_dyn_arithmetic(%a : !asl.bits.dyn, %b : !asl.bits.dyn, %i : !asl.int) {
  // CHECK: asl.add_bits %arg0, %arg1 : !asl.bits.dyn
  %0 = asl.add_bits %a, %b : !asl.bits.dyn
  // CHECK: asl.sub_bits %arg0, %arg1 : !asl.bits.dyn
  %1 = asl.sub_bits %a, %b : !asl.bits.dyn
  // CHECK: asl.and_bits %arg0, %arg1 : !asl.bits.dyn
  %2 = asl.and_bits %a, %b : !asl.bits.dyn
  // CHECK: asl.or_bits %arg0, %arg1 : !asl.bits.dyn
  %3 = asl.or_bits %a, %b : !asl.bits.dyn
  // CHECK: asl.xor_bits %arg0, %arg1 : !asl.bits.dyn
  %4 = asl.xor_bits %a, %b : !asl.bits.dyn
  // CHECK: asl.not_bits %arg0 : !asl.bits.dyn
  %5 = asl.not_bits %a : !asl.bits.dyn
  // CHECK: asl.eq_bits %arg0, %arg1 : !asl.bits.dyn
  %6 = asl.eq_bits %a, %b : !asl.bits.dyn
  // CHECK: asl.add_bits_int %arg0, %arg2 : !asl.bits.dyn
  %7 = asl.add_bits_int %a, %i : !asl.bits.dyn, !asl.int -> !asl.bits.dyn
  // CHECK: asl.lsl %arg0, %arg2 : !asl.bits.dyn
  %8 = asl.lsl %a, %i : !asl.bits.dyn, !asl.int -> !asl.bits.dyn
  return
}

// CHECK-LABEL: func.func @test_dyn_concat
func.func @test_dyn_concat(%a : !asl.bits.dyn, %b : !asl.bits.dyn) {
  // CHECK: asl.concat %arg0, %arg1 : !asl.bits.dyn, !asl.bits.dyn -> !asl.bits.dyn
  %0 = asl.concat %a, %b : !asl.bits.dyn, !asl.bits.dyn -> !asl.bits.dyn
  return
}

// CHECK-LABEL: func.func @test_dyn_cvt
func.func @test_dyn_cvt(%d : !asl.bits.dyn) {
  // CHECK: asl.cvt_bits_uint %arg0 : !asl.bits.dyn
  %0 = asl.cvt_bits_uint %d : !asl.bits.dyn -> !asl.int
  // CHECK: asl.cvt_bits_sint %arg0 : !asl.bits.dyn
  %1 = asl.cvt_bits_sint %d : !asl.bits.dyn -> !asl.int
  return
}

// CHECK-LABEL: func.func @test_dyn_get_bit
func.func @test_dyn_get_bit(%d : !asl.bits.dyn, %i : !asl.int) {
  // CHECK: asl.get_bit %arg0, %arg1 : !asl.bits.dyn
  %0 = asl.get_bit %d, %i : !asl.bits.dyn -> !asl.bits<1>
  return
}

// CHECK-LABEL: func.func @test_dyn_extend_from_dyn
// Extend ops accept !asl.bits.dyn inputs too.
func.func @test_dyn_extend_from_dyn(%d : !asl.bits.dyn, %w : !asl.int) {
  // CHECK: asl.zero_extend.dyn %arg0, %arg1 : !asl.bits.dyn
  %0 = asl.zero_extend.dyn %d, %w : !asl.bits.dyn
  // CHECK: asl.slice.dyn %arg0, %arg1, %arg1 : !asl.bits.dyn
  %1 = asl.slice.dyn %d, %w, %w : !asl.bits.dyn
  return
}
