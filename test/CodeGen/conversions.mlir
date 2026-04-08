// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: int64_t test_cvt_bits_uint(uint64_t arg0) {
// CHECK:   return ((int64_t)arg0);
func.func @test_cvt_bits_uint(%x : !asl.bits<32>) -> !asl.int {
  %0 = asl.cvt_bits_uint %x : !asl.bits<32> -> !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: int64_t test_cvt_bits_sint(uint64_t arg0) {
// CHECK:   return (bv_to_s64(arg0, 32));
func.func @test_cvt_bits_sint(%x : !asl.bits<32>) -> !asl.int {
  %0 = asl.cvt_bits_sint %x : !asl.bits<32> -> !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: uint64_t test_cvt_int_bits(int64_t arg0) {
// CHECK:   return ((uint64_t)arg0 & BV_MASK(16));
func.func @test_cvt_int_bits(%x : !asl.int) -> !asl.bits<16> {
  %0 = asl.cvt_int_bits %x : !asl.int -> !asl.bits<16>
  return %0 : !asl.bits<16>
}

// CHECK-LABEL: uint64_t test_zero_extend(uint64_t arg0) {
// CHECK:   return (arg0 & BV_MASK(32));
func.func @test_zero_extend(%x : !asl.bits<16>) -> !asl.bits<32> {
  %0 = asl.zero_extend %x : !asl.bits<16> -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: uint64_t test_sign_extend(uint64_t arg0) {
// CHECK:   return (asl_SignExtend(arg0, 16, 32));
func.func @test_sign_extend(%x : !asl.bits<16>) -> !asl.bits<32> {
  %0 = asl.sign_extend %x : !asl.bits<16> -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: uint64_t test_truncate(uint64_t arg0) {
// CHECK:   return (arg0 & BV_MASK(8));
func.func @test_truncate(%x : !asl.bits<32>) -> !asl.bits<8> {
  %0 = asl.truncate %x : !asl.bits<32> -> !asl.bits<8>
  return %0 : !asl.bits<8>
}
