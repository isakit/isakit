// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_slicing
asl.func @test_slicing(%x : !asl.bits<32>, %hi : !asl.int, %lo : !asl.int, %w : !asl.int) {
  // CHECK: asl.slice %arg0, %arg1, %arg2 : !asl.bits<32> -> !asl.bits<8>
  %0 = asl.slice %x, %hi, %lo : !asl.bits<32> -> !asl.bits<8>
  // CHECK: asl.slice_width
  %1 = asl.slice_width %x, %lo, %w : !asl.bits<32> -> !asl.bits<8>
  // CHECK: asl.slice_elem
  %2 = asl.slice_elem %x, %lo, %w : !asl.bits<32> -> !asl.bits<8>
  asl.return
}

// CHECK-LABEL: asl.func @test_set_slice
asl.func @test_set_slice(%x : !asl.bits<32>, %hi : !asl.int, %lo : !asl.int,
                          %w : !asl.int, %v8 : !asl.bits<8>) {
  // CHECK: asl.set_slice %arg0, %arg1, %arg2, %arg4 : !asl.bits<32>, !asl.bits<8> -> !asl.bits<32>
  %0 = asl.set_slice %x, %hi, %lo, %v8 : !asl.bits<32>, !asl.bits<8> -> !asl.bits<32>
  // CHECK: asl.set_slice_width
  %1 = asl.set_slice_width %x, %lo, %w, %v8 : !asl.bits<32>, !asl.bits<8> -> !asl.bits<32>
  asl.return
}

// CHECK-LABEL: asl.func @test_get_set_bit
asl.func @test_get_set_bit(%x : !asl.bits<32>, %i : !asl.int, %b : !asl.bits<1>) {
  // CHECK: asl.get_bit %arg0, %arg1 : !asl.bits<32> -> !asl.bits<1>
  %0 = asl.get_bit %x, %i : !asl.bits<32> -> !asl.bits<1>
  // CHECK: asl.set_bit %arg0, %arg1, %arg2 : !asl.bits<32>, !asl.bits<1> -> !asl.bits<32>
  %1 = asl.set_bit %x, %i, %b : !asl.bits<32>, !asl.bits<1> -> !asl.bits<32>
  asl.return
}

// CHECK-LABEL: asl.func @test_concat_replicate
asl.func @test_concat_replicate(%hi : !asl.bits<16>, %lo : !asl.bits<16>,
                                 %byte : !asl.bits<8>, %n : !asl.int) {
  // CHECK: asl.concat %arg0, %arg1 : !asl.bits<16>, !asl.bits<16> -> !asl.bits<32>
  %0 = asl.concat %hi, %lo : !asl.bits<16>, !asl.bits<16> -> !asl.bits<32>
  // CHECK: asl.replicate %arg2, %arg3 : !asl.bits<8>, !asl.int -> !asl.bits<32>
  %1 = asl.replicate %byte, %n : !asl.bits<8>, !asl.int -> !asl.bits<32>
  // CHECK: asl.zeros : !asl.bits<32>
  %2 = asl.zeros : !asl.bits<32>
  // CHECK: asl.ones : !asl.bits<32>
  %3 = asl.ones : !asl.bits<32>
  asl.return
}
