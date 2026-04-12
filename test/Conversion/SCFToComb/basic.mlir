// RUN: %sl-opt --scf-to-comb %s | FileCheck %s

// Basic scf.if with results becomes comb.mux.
// CHECK-LABEL: func.func @diamond
// CHECK-SAME: (%[[ARG0:.*]]: i32, %[[COND:.*]]: i1)
// CHECK-NOT: scf.if
// CHECK-DAG: %[[ADD:.*]] = arith.addi %[[ARG0]], %[[ARG0]]
// CHECK-DAG: %[[MUL:.*]] = arith.muli %[[ARG0]], %[[ARG0]]
// CHECK: comb.mux %[[COND]], %[[ADD]], %[[MUL]]
// CHECK: return
func.func @diamond(%arg0: i32, %cond: i1) -> i32 {
  %result = scf.if %cond -> i32 {
    %0 = arith.addi %arg0, %arg0 : i32
    scf.yield %0 : i32
  } else {
    %1 = arith.muli %arg0, %arg0 : i32
    scf.yield %1 : i32
  }
  return %result : i32
}

// Multiple results.
// CHECK-LABEL: func.func @multi_result
// CHECK-NOT: scf.if
// CHECK: comb.mux
// CHECK: comb.mux
// CHECK: return
func.func @multi_result(%arg0: i32, %arg1: i32, %cond: i1) -> (i32, i32) {
  %r0, %r1 = scf.if %cond -> (i32, i32) {
    %0 = arith.addi %arg0, %arg1 : i32
    %1 = arith.subi %arg0, %arg1 : i32
    scf.yield %0, %1 : i32, i32
  } else {
    %0 = arith.muli %arg0, %arg1 : i32
    %1 = arith.divui %arg0, %arg1 : i32
    scf.yield %0, %1 : i32, i32
  }
  return %r0, %r1 : i32, i32
}

// scf.if without results: regions are inlined, no mux needed.
// CHECK-LABEL: func.func @no_results
// CHECK-NOT: scf.if
// CHECK: return
func.func @no_results(%cond: i1) {
  scf.if %cond {
    scf.yield
  }
  return
}

// Nested scf.if: inner is lowered before outer.
// CHECK-LABEL: func.func @nested
// CHECK-NOT: scf.if
// CHECK: comb.mux
// CHECK: comb.mux
// CHECK: return
func.func @nested(%arg0: i32, %c1: i1, %c2: i1) -> i32 {
  %result = scf.if %c1 -> i32 {
    %inner = scf.if %c2 -> i32 {
      %0 = arith.addi %arg0, %arg0 : i32
      scf.yield %0 : i32
    } else {
      %1 = arith.subi %arg0, %arg0 : i32
      scf.yield %1 : i32
    }
    scf.yield %inner : i32
  } else {
    %2 = arith.muli %arg0, %arg0 : i32
    scf.yield %2 : i32
  }
  return %result : i32
}

// Non-integer type (hw.struct).
// CHECK-LABEL: func.func @struct_type
// CHECK-NOT: scf.if
// CHECK: comb.mux
// CHECK: return
func.func @struct_type(%a: !hw.struct<x: i32>, %b: !hw.struct<x: i32>, %cond: i1) -> !hw.struct<x: i32> {
  %result = scf.if %cond -> !hw.struct<x: i32> {
    scf.yield %a : !hw.struct<x: i32>
  } else {
    scf.yield %b : !hw.struct<x: i32>
  }
  return %result : !hw.struct<x: i32>
}
