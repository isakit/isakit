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
  %0 = arith.constant 255 : i8
  %1 = arith.constant 0 : i32
  return
}

// CHECK-LABEL: void test_arith_constant(void) {
// CHECK:   return;
func.func @test_arith_constant() {
  %true = arith.constant true
  %c42 = arith.constant 42 : i32
  return
}
