// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: int64_t test_add_int(int64_t arg0, int64_t arg1) {
// CHECK:   return (arg0 + arg1);
func.func @test_add_int(%a : !asl.int, %b : !asl.int) -> !asl.int {
  %0 = asl.add_int %a, %b : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: int64_t test_sub_int(int64_t arg0, int64_t arg1) {
// CHECK:   return (arg0 - arg1);
func.func @test_sub_int(%a : !asl.int, %b : !asl.int) -> !asl.int {
  %0 = asl.sub_int %a, %b : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: int64_t test_exp_int(int64_t arg0, int64_t arg1) {
// CHECK:   return (asl_exp_int(arg0, arg1));
func.func @test_exp_int(%a : !asl.int, %b : !asl.int) -> !asl.int {
  %0 = asl.exp_int %a, %b : !asl.int
  return %0 : !asl.int
}

// CHECK-LABEL: uint64_t test_eq_int(int64_t arg0, int64_t arg1) {
// CHECK:   return (arg0 == arg1);
func.func @test_eq_int(%a : !asl.int, %b : !asl.int) -> i1 {
  %0 = asl.eq_int %a, %b : !asl.int
  return %0 : i1
}

// CHECK-LABEL: uint64_t test_ne_int(int64_t arg0, int64_t arg1) {
// CHECK:   return (arg0 != arg1);
func.func @test_ne_int(%a : !asl.int, %b : !asl.int) -> i1 {
  %0 = asl.ne_int %a, %b : !asl.int
  return %0 : i1
}

// CHECK-LABEL: uint64_t test_le_int(int64_t arg0, int64_t arg1) {
// CHECK:   return (arg0 <= arg1);
func.func @test_le_int(%a : !asl.int, %b : !asl.int) -> i1 {
  %0 = asl.le_int %a, %b : !asl.int
  return %0 : i1
}
