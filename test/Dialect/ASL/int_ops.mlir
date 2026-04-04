// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_int_arithmetic
asl.func @test_int_arithmetic(%a : !asl.int, %b : !asl.int) -> !asl.int {
  // CHECK: asl.add_int
  %0 = asl.add_int %a, %b : !asl.int
  // CHECK: asl.sub_int
  %1 = asl.sub_int %a, %b : !asl.int
  // CHECK: asl.mul_int
  %2 = asl.mul_int %a, %b : !asl.int
  // CHECK: asl.div_int
  %3 = asl.div_int %a, %b : !asl.int
  // CHECK: asl.fdiv_int
  %4 = asl.fdiv_int %a, %b : !asl.int
  // CHECK: asl.frem_int
  %5 = asl.frem_int %a, %b : !asl.int
  // CHECK: asl.exp_int
  %6 = asl.exp_int %a, %b : !asl.int
  // CHECK: asl.shl_int
  %7 = asl.shl_int %a, %b : !asl.int
  // CHECK: asl.shr_int
  %8 = asl.shr_int %a, %b : !asl.int
  // CHECK: asl.neg_int
  %9 = asl.neg_int %a : !asl.int
  asl.return %0 : !asl.int
}

// CHECK-LABEL: asl.func @test_int_comparisons
asl.func @test_int_comparisons(%a : !asl.int, %b : !asl.int) {
  // CHECK: asl.eq_int
  %0 = asl.eq_int %a, %b : !asl.int
  // CHECK: asl.ne_int
  %1 = asl.ne_int %a, %b : !asl.int
  // CHECK: asl.lt_int
  %2 = asl.lt_int %a, %b : !asl.int
  // CHECK: asl.le_int
  %3 = asl.le_int %a, %b : !asl.int
  // CHECK: asl.gt_int
  %4 = asl.gt_int %a, %b : !asl.int
  // CHECK: asl.ge_int
  %5 = asl.ge_int %a, %b : !asl.int
  asl.return
}
