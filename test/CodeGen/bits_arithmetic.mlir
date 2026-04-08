// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: uint64_t test_add_bits(uint64_t arg0, uint64_t arg1) {
// CHECK:   return (bv_add(arg0, arg1, 32));
func.func @test_add_bits(%a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.add_bits %a, %b : !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: uint64_t test_add_bits_int(uint64_t arg0, int64_t arg1) {
// CHECK:   return (bv_add(arg0, (uint64_t)arg1, 32));
func.func @test_add_bits_int(%a : !asl.bits<32>, %b : !asl.int) -> !asl.bits<32> {
  %0 = asl.add_bits_int %a, %b : !asl.bits<32>, !asl.int -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: bool test_eq_bits(uint64_t arg0, uint64_t arg1) {
// CHECK:   return (arg0 == arg1);
func.func @test_eq_bits(%a : !asl.bits<32>, %b : !asl.bits<32>) -> i1 {
  %0 = asl.eq_bits %a, %b : !asl.bits<32>
  return %0 : i1
}

// CHECK-LABEL: uint64_t test_not_bits(uint64_t arg0) {
// CHECK:   return (bv_not(arg0, 32));
func.func @test_not_bits(%a : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.not_bits %a : !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: uint64_t test_cvt_int_bits(int64_t arg0) {
// CHECK:   return ((uint64_t)arg0 & BV_MASK(16));
func.func @test_cvt_int_bits(%a : !asl.int) -> !asl.bits<16> {
  %0 = asl.cvt_int_bits %a : !asl.int -> !asl.bits<16>
  return %0 : !asl.bits<16>
}
