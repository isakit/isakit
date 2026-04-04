// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_real_ops
asl.func @test_real_ops(%a : !asl.real, %b : !asl.real, %i : !asl.int) {
  // CHECK: asl.add_real
  %0 = asl.add_real %a, %b : !asl.real
  // CHECK: asl.sub_real
  %1 = asl.sub_real %a, %b : !asl.real
  // CHECK: asl.mul_real
  %2 = asl.mul_real %a, %b : !asl.real
  // CHECK: asl.div_real
  %3 = asl.div_real %a, %b : !asl.real
  // CHECK: asl.neg_real
  %4 = asl.neg_real %a : !asl.real
  // CHECK: asl.abs_real
  %5 = asl.abs_real %a : !asl.real
  // CHECK: asl.exp_real %arg0, %arg2 : !asl.real, !asl.int
  %6 = asl.exp_real %a, %i : !asl.real, !asl.int
  // CHECK: asl.sqrt_real %arg0, %arg2 : !asl.real, !asl.int
  %7 = asl.sqrt_real %a, %i : !asl.real, !asl.int
  // CHECK: asl.mul_int_real %arg2, %arg0 : !asl.int, !asl.real
  %8 = asl.mul_int_real %i, %a : !asl.int, !asl.real
  // CHECK: asl.mul_real_int %arg0, %arg2 : !asl.real, !asl.int
  %9 = asl.mul_real_int %a, %i : !asl.real, !asl.int
  asl.return
}

// CHECK-LABEL: asl.func @test_real_comparisons
asl.func @test_real_comparisons(%a : !asl.real, %b : !asl.real) {
  // CHECK: asl.eq_real
  %0 = asl.eq_real %a, %b : !asl.real
  // CHECK: asl.ne_real
  %1 = asl.ne_real %a, %b : !asl.real
  // CHECK: asl.lt_real
  %2 = asl.lt_real %a, %b : !asl.real
  // CHECK: asl.le_real
  %3 = asl.le_real %a, %b : !asl.real
  // CHECK: asl.gt_real
  %4 = asl.gt_real %a, %b : !asl.real
  // CHECK: asl.ge_real
  %5 = asl.ge_real %a, %b : !asl.real
  asl.return
}

// CHECK-LABEL: asl.func @test_enum_ops
asl.func @test_enum_ops(%a : !asl.enum<"Color">, %b : !asl.enum<"Color">) {
  // CHECK: asl.eq_enum %arg0, %arg1 : !asl.enum<"Color">
  %0 = asl.eq_enum %a, %b : !asl.enum<"Color">
  // CHECK: asl.ne_enum
  %1 = asl.ne_enum %a, %b : !asl.enum<"Color">
  asl.return
}

// CHECK-LABEL: asl.func @test_string_ops
asl.func @test_string_ops(%a : !asl.string, %b : !asl.string, %i : !asl.int) {
  // CHECK: asl.eq_string
  %0 = asl.eq_string %a, %b : !asl.string
  // CHECK: asl.ne_string
  %1 = asl.ne_string %a, %b : !asl.string
  // CHECK: asl.concat_string
  %2 = asl.concat_string %a, %b : !asl.string
  // CHECK: asl.to_string %arg2 : !asl.int -> !asl.string
  %3 = asl.to_string %i : !asl.int -> !asl.string
  asl.return
}

// CHECK-LABEL: asl.func @test_array_ops
asl.func @test_array_ops(%arr : !asl.array<4, !asl.bits<64>>, %idx : !asl.int,
                          %val : !asl.bits<64>) {
  // CHECK: asl.array_get %arg0, %arg1
  %v = asl.array_get %arr, %idx : !asl.array<4, !asl.bits<64>>, !asl.int -> !asl.bits<64>
  // CHECK: asl.array_set %arg0, %arg1, %arg2
  %arr2 = asl.array_set %arr, %idx, %val : !asl.array<4, !asl.bits<64>>, !asl.int, !asl.bits<64> -> !asl.array<4, !asl.bits<64>>
  asl.return
}

// CHECK-LABEL: asl.func @test_enum_array_ops
asl.func @test_enum_array_ops(%arr : !asl.enum_array<"Color", !asl.bits<8>>,
                               %label : !asl.enum<"Color">, %val : !asl.bits<8>) {
  // CHECK: asl.enum_array_get %arg0, %arg1
  %v = asl.enum_array_get %arr, %label : !asl.enum_array<"Color", !asl.bits<8>>, !asl.enum<"Color"> -> !asl.bits<8>
  // CHECK: asl.enum_array_set %arg0, %arg1, %arg2
  %arr2 = asl.enum_array_set %arr, %label, %val : !asl.enum_array<"Color", !asl.bits<8>>, !asl.enum<"Color">, !asl.bits<8> -> !asl.enum_array<"Color", !asl.bits<8>>
  asl.return
}

// CHECK-LABEL: asl.func @test_misc
asl.func @test_misc(%cond : i1) {
  // CHECK: asl.assert %arg0, "test assertion"
  asl.assert %cond, "test assertion"
  // CHECK: asl.print
  asl.print
  // CHECK: asl.arbitrary : !asl.bits<32>
  %v = asl.arbitrary : !asl.bits<32>
  asl.return
}
