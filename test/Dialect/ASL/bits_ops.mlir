// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_bits_arithmetic
asl.func @test_bits_arithmetic(%a : !asl.bits<32>, %b : !asl.bits<32>) {
  // CHECK: asl.add_bits %arg0, %arg1 : !asl.bits<32>
  %0 = asl.add_bits %a, %b : !asl.bits<32>
  // CHECK: asl.sub_bits
  %1 = asl.sub_bits %a, %b : !asl.bits<32>
  // CHECK: asl.and_bits
  %2 = asl.and_bits %a, %b : !asl.bits<32>
  // CHECK: asl.or_bits
  %3 = asl.or_bits %a, %b : !asl.bits<32>
  // CHECK: asl.xor_bits
  %4 = asl.xor_bits %a, %b : !asl.bits<32>
  // CHECK: asl.not_bits %arg0 : !asl.bits<32>
  %5 = asl.not_bits %a : !asl.bits<32>
  asl.return
}

// CHECK-LABEL: asl.func @test_bits_comparisons
asl.func @test_bits_comparisons(%a : !asl.bits<32>, %b : !asl.bits<32>) {
  // CHECK: asl.eq_bits %arg0, %arg1 : !asl.bits<32>
  %0 = asl.eq_bits %a, %b : !asl.bits<32>
  // CHECK: asl.ne_bits
  %1 = asl.ne_bits %a, %b : !asl.bits<32>
  asl.return
}

// CHECK-LABEL: asl.func @test_mixed_bits_int
asl.func @test_mixed_bits_int(%bv : !asl.bits<32>, %i : !asl.int) {
  // CHECK: asl.add_bits_int %arg0, %arg1 : !asl.bits<32>, !asl.int -> !asl.bits<32>
  %0 = asl.add_bits_int %bv, %i : !asl.bits<32>, !asl.int -> !asl.bits<32>
  // CHECK: asl.sub_bits_int
  %1 = asl.sub_bits_int %bv, %i : !asl.bits<32>, !asl.int -> !asl.bits<32>
  asl.return
}

// CHECK-LABEL: asl.func @test_shifts
asl.func @test_shifts(%x : !asl.bits<32>, %s : !asl.int) {
  // CHECK: asl.lsl %arg0, %arg1 : !asl.bits<32>, !asl.int -> !asl.bits<32>
  %0 = asl.lsl %x, %s : !asl.bits<32>, !asl.int -> !asl.bits<32>
  // CHECK: asl.lsr
  %1 = asl.lsr %x, %s : !asl.bits<32>, !asl.int -> !asl.bits<32>
  // CHECK: asl.asr
  %2 = asl.asr %x, %s : !asl.bits<32>, !asl.int -> !asl.bits<32>
  // CHECK: asl.ror
  %3 = asl.ror %x, %s : !asl.bits<32>, !asl.int -> !asl.bits<32>
  asl.return
}
