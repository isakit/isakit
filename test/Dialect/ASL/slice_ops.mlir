// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: func.func @test_slicing
func.func @test_slicing(%x : i32, %hi : !asl.int, %lo : !asl.int, %w : !asl.int) {
  // CHECK: asl.slice %arg0, %arg1, %arg2 : i32 -> i8
  %0 = asl.slice %x, %hi, %lo : i32 -> i8
  // CHECK: asl.slice_width
  %1 = asl.slice_width %x, %lo, %w : i32 -> i8
  // CHECK: asl.slice_elem
  %2 = asl.slice_elem %x, %lo, %w : i32 -> i8
  return
}

// CHECK-LABEL: func.func @test_set_slice
func.func @test_set_slice(%x : i32, %hi : !asl.int, %lo : !asl.int,
                          %w : !asl.int, %v8 : i8) {
  // CHECK: asl.set_slice %arg0, %arg1, %arg2, %arg4 : i32, i8 -> i32
  %0 = asl.set_slice %x, %hi, %lo, %v8 : i32, i8 -> i32
  // CHECK: asl.set_slice_width
  %1 = asl.set_slice_width %x, %lo, %w, %v8 : i32, i8 -> i32
  return
}

// CHECK-LABEL: func.func @test_get_set_bit
func.func @test_get_set_bit(%x : i32, %i : !asl.int, %b : i1) {
  // CHECK: asl.get_bit %arg0, %arg1 : i32 -> i1
  %0 = asl.get_bit %x, %i : i32 -> i1
  // CHECK: asl.set_bit %arg0, %arg1, %arg2 : i32, i1 -> i32
  %1 = asl.set_bit %x, %i, %b : i32, i1 -> i32
  return
}

// CHECK-LABEL: func.func @test_concat_replicate
func.func @test_concat_replicate(%hi : i16, %lo : i16,
                                 %byte : i8, %n : !asl.int) {
  // CHECK: asl.concat %arg0, %arg1 : i16, i16 -> i32
  %0 = asl.concat %hi, %lo : i16, i16 -> i32
  // CHECK: asl.replicate %arg2, %arg3 : i8, !asl.int -> i32
  %1 = asl.replicate %byte, %n : i8, !asl.int -> i32
  // CHECK: asl.zeros : i32
  %2 = asl.zeros : i32
  // CHECK: asl.ones : i32
  %3 = asl.ones : i32
  return
}
