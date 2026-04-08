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

// Single-use expressions are inlined into the return.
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

// CHECK-LABEL: bool test_eq_int(int64_t arg0, int64_t arg1) {
// CHECK:   return (arg0 == arg1);
func.func @test_eq_int(%a : !asl.int, %b : !asl.int) -> i1 {
  %0 = asl.eq_int %a, %b : !asl.int
  return %0 : i1
}

// CHECK-LABEL: bool test_le_int(int64_t arg0, int64_t arg1) {
// CHECK:   return (arg0 <= arg1);
func.func @test_le_int(%a : !asl.int, %b : !asl.int) -> i1 {
  %0 = asl.le_int %a, %b : !asl.int
  return %0 : i1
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

// Constants inlined into slice_width call.
// CHECK-LABEL: uint64_t test_slice_width(uint64_t arg0) {
// CHECK:   return (bv_slice_width(arg0, (4LL), (8LL)));
func.func @test_slice_width(%a : !asl.bits<32>) -> !asl.bits<8> {
  %lo = asl.const.int 4
  %w = asl.const.int 8
  %0 = asl.slice_width %a, %lo, %w : !asl.bits<32> -> !asl.bits<8>
  return %0 : !asl.bits<8>
}

// CHECK-LABEL: void test_arith_constant(void) {
// CHECK:   return;
func.func @test_arith_constant() {
  %true = arith.constant true
  %c42 = arith.constant 42 : i32
  return
}

// CHECK-LABEL: bool test_arith_xori(bool arg0) {
// CHECK:   return (arg0 ^ (true));
func.func @test_arith_xori(%x : i1) -> i1 {
  %true = arith.constant true
  %0 = arith.xori %x, %true : i1
  return %0 : i1
}

// CHECK-LABEL: int32_t test_arith_extui(bool arg0) {
// CHECK:   return ((int32_t)arg0);
func.func @test_arith_extui(%x : i1) -> i32 {
  %0 = arith.extui %x : i1 to i32
  return %0 : i32
}

// CHECK-LABEL: uint64_t test_concat(uint64_t arg0, uint64_t arg1) {
// CHECK:   return (bv_concat(arg0, 16, arg1, 16));
func.func @test_concat(%a : !asl.bits<16>, %b : !asl.bits<16>) -> !asl.bits<32> {
  %0 = asl.concat %a, %b : !asl.bits<16>, !asl.bits<16> -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// Calls are never inlined (side effects).
// CHECK-LABEL: uint64_t test_call_with_result(uint64_t arg0) {
// CHECK:   uint64_t v0 = callee(arg0);
// CHECK:   return v0;
func.func @callee(%x : !asl.bits<32>) -> !asl.bits<32> {
  return %x : !asl.bits<32>
}
func.func @test_call_with_result(%a : !asl.bits<32>) -> !asl.bits<32> {
  %0 = func.call @callee(%a) : (!asl.bits<32>) -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: void test_call_void(uint64_t arg0) {
// CHECK:   void_callee(arg0);
func.func @void_callee(%x : !asl.bits<32>) {
  return
}
func.func @test_call_void(%a : !asl.bits<32>) {
  func.call @void_callee(%a) : (!asl.bits<32>) -> ()
  return
}

// CHECK-LABEL: void test_globals(void) {
// CHECK:   uint64_t v0 = _PC;
// CHECK:   _PC = v0;
func.func @test_globals() {
  %0 = asl.read_global "_PC" : !asl.bits<32>
  asl.write_global "_PC", %0 : !asl.bits<32>
  %1 = asl.read_global "_PC" : !asl.bits<32>
  return
}

// CHECK-LABEL: uint64_t test_array_get(asl_array_31_uint64_t arg0, int64_t arg1) {
// CHECK:   return (arg0.data[arg1]);
func.func @test_array_get(%arr : !asl.array<31, !asl.bits<32>>, %i : !asl.int) -> !asl.bits<32> {
  %0 = asl.array_get %arr, %i : !asl.array<31, !asl.bits<32>>, !asl.int -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: asl_array_31_uint64_t test_array_set(asl_array_31_uint64_t arg0, int64_t arg1, uint64_t arg2) {
// CHECK:   arg0.data[arg1] = arg2;
// CHECK:   return arg0;
func.func @test_array_set(%arr : !asl.array<31, !asl.bits<32>>, %i : !asl.int, %v : !asl.bits<32>) -> !asl.array<31, !asl.bits<32>> {
  %0 = asl.array_set %arr, %i, %v : !asl.array<31, !asl.bits<32>>, !asl.int, !asl.bits<32> -> !asl.array<31, !asl.bits<32>>
  return %0 : !asl.array<31, !asl.bits<32>>
}

// Multi-use values get a variable.
// CHECK-LABEL: uint64_t test_multi_use(uint64_t arg0, uint64_t arg1) {
// CHECK:   uint64_t v0 = bv_add(arg0, arg1, 32);
// CHECK:   return (bv_add(v0, v0, 32));
func.func @test_multi_use(%a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.add_bits %a, %b : !asl.bits<32>
  %1 = asl.add_bits %0, %0 : !asl.bits<32>
  return %1 : !asl.bits<32>
}

// CHECK-LABEL: uint64_t test_cond_br(bool arg0, uint64_t arg1, uint64_t arg2) {
// CHECK:   uint64_t bb0_arg0;
// CHECK:   if (arg0) {
// CHECK:     bb0_arg0 = arg1;
// CHECK:     goto bb0;
// CHECK:   } else {
// CHECK:     bb0_arg0 = arg2;
// CHECK:     goto bb0;
// CHECK:   }
// CHECK: bb0:;
// CHECK:   return bb0_arg0;
func.func @test_cond_br(%cond : i1, %a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  cf.cond_br %cond, ^bb1(%a : !asl.bits<32>), ^bb1(%b : !asl.bits<32>)
^bb1(%result : !asl.bits<32>):
  return %result : !asl.bits<32>
}

// CHECK-LABEL: int64_t test_br(int64_t arg0, int64_t arg1) {
// CHECK:   int64_t bb0_arg0;
// CHECK:   int64_t bb0_arg1;
// CHECK:   bb0_arg0 = arg0;
// CHECK:   bb0_arg1 = arg1;
// CHECK:   goto bb0;
// CHECK: bb0:;
// CHECK:   return (bb0_arg0 + bb0_arg1);
func.func @test_br(%x : !asl.int, %y : !asl.int) -> !asl.int {
  cf.br ^bb1(%x, %y : !asl.int, !asl.int)
^bb1(%a : !asl.int, %b : !asl.int):
  %sum = asl.add_int %a, %b : !asl.int
  return %sum : !asl.int
}

// CHECK-LABEL: uint64_t test_scf_if(bool arg0, uint64_t arg1, uint64_t arg2) {
// CHECK:   uint64_t v0;
// CHECK:   if (arg0) {
// CHECK:     v0 = arg1;
// CHECK:   } else {
// CHECK:     v0 = arg2;
// CHECK:   }
// CHECK:   return v0;
func.func @test_scf_if(%cond : i1, %a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %r = scf.if %cond -> !asl.bits<32> {
    scf.yield %a : !asl.bits<32>
  } else {
    scf.yield %b : !asl.bits<32>
  }
  return %r : !asl.bits<32>
}

// CHECK-LABEL: int64_t test_scf_while(int64_t arg0) {
// CHECK:   int64_t v0 = arg0;
// CHECK:   while (1) {
// CHECK:     if (!(v0 <= (10LL))) break;
// CHECK:     v0 = (v0 + (1LL));
// CHECK:   }
// CHECK:   return v0;
func.func @test_scf_while(%init : !asl.int) -> !asl.int {
  %c1 = asl.const.int 1
  %c10 = asl.const.int 10
  %r = scf.while (%i = %init) : (!asl.int) -> !asl.int {
    %cond = asl.le_int %i, %c10 : !asl.int
    scf.condition(%cond) %i : !asl.int
  } do {
  ^bb0(%arg : !asl.int):
    %next = asl.add_int %arg, %c1 : !asl.int
    scf.yield %next : !asl.int
  }
  return %r : !asl.int
}

// CHECK-LABEL: int32_t test_index_switch(int64_t arg0, int32_t arg1, int32_t arg2) {
// CHECK:   int32_t v0;
// CHECK:   switch (arg0) {
// CHECK:   case 0: {
// CHECK:     v0 = arg1;
// CHECK:   } break;
// CHECK:   case 1: {
// CHECK:     v0 = arg2;
// CHECK:   } break;
// CHECK:   default: {
// CHECK:     v0 = (0);
// CHECK:   } break;
// CHECK:   }
// CHECK:   return v0;
func.func @test_index_switch(%idx : index, %a : i32, %b : i32) -> i32 {
  %r = scf.index_switch %idx -> i32
  case 0 {
    scf.yield %a : i32
  }
  case 1 {
    scf.yield %b : i32
  }
  default {
    %c0 = arith.constant 0 : i32
    scf.yield %c0 : i32
  }
  return %r : i32
}
