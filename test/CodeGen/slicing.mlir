// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: uint64_t test_slice_width(uint64_t arg0) {
// CHECK:   return (bv_slice_width(arg0, (4LL), (8LL)));
func.func @test_slice_width(%a : !asl.bits<32>) -> !asl.bits<8> {
  %lo = asl.const.int 4
  %w = asl.const.int 8
  %0 = asl.slice_width %a, %lo, %w : !asl.bits<32> -> !asl.bits<8>
  return %0 : !asl.bits<8>
}

// CHECK-LABEL: uint64_t test_concat(uint64_t arg0, uint64_t arg1) {
// CHECK:   return (bv_concat(arg0, 16, arg1, 16));
func.func @test_concat(%a : !asl.bits<16>, %b : !asl.bits<16>) -> !asl.bits<32> {
  %0 = asl.concat %a, %b : !asl.bits<16>, !asl.bits<16> -> !asl.bits<32>
  return %0 : !asl.bits<32>
}
