// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: uint64_t test_slice_width(uint64_t arg0) {
// CHECK:   return (bv_slice_width(arg0, (4LL), (8LL)));
func.func @test_slice_width(%a : i32) -> i8 {
  %lo = asl.const.int 4
  %w = asl.const.int 8
  %0 = asl.slice_width %a, %lo, %w : i32 -> i8
  return %0 : i8
}

// CHECK-LABEL: uint64_t test_concat(uint64_t arg0, uint64_t arg1) {
// CHECK:   return (bv_concat(arg0, 16, arg1, 16));
func.func @test_concat(%a : i16, %b : i16) -> i32 {
  %0 = asl.concat %a, %b : i16, i16 -> i32
  return %0 : i32
}
