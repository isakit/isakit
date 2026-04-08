// RUN: %asl-translate --export-c %s | FileCheck %s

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
