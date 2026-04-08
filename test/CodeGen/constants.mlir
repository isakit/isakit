// RUN: %asl-translate --export-c %s | FileCheck %s

// Constants are inlined, no variable declarations.
// CHECK-LABEL: void test_int_const(void) {
// CHECK:   return;
func.func @test_int_const() {
  %0 = asl.const.int 42
  %1 = asl.const.int -1
  return
}

// CHECK-LABEL: void test_bits_const(void) {
// CHECK:   return;
func.func @test_bits_const() {
  %0 = asl.const.bits 255 : !asl.bits<8>
  %1 = asl.const.bits 0 : !asl.bits<32>
  return
}

// CHECK-LABEL: void test_arith_constant(void) {
// CHECK:   return;
func.func @test_arith_constant() {
  %true = arith.constant true
  %c42 = arith.constant 42 : i32
  return
}
