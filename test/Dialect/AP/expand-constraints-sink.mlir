// RUN: %sl-opt --ap-expand-constraints %s --split-input-file | FileCheck %s
//
// Regression tests for sinkIfUsers crash when the expanded scf.if has nested
// scf.if ops (3+ constraint values) and transitive users to sink.

// Constrained integer (range) used as a dynamic bitvector index.
// CHECK-LABEL: func.func @sink_extract
// CHECK-NOT: ap.constrain
// CHECK: scf.if
func.func @sink_extract(%arg0: i8, %arg1: !ap.int) -> i1 {
  %c0 = ap.constant 0 : !ap.int
  %c7 = ap.constant 7 : !ap.int
  %c1_idx = arith.constant 1 : index
  %nc = ap.constrain %arg1, [%c0, %c7] : !ap.int
  %bv = ap.bits.from_static %arg0 : i8 -> !ap.bits
  %idx = ap.to_index %nc : !ap.int -> index
  %ext = ap.bits.extract %bv, %idx, %c1_idx : !ap.bits
  %res = ap.bits.to_static %ext : !ap.bits -> i1
  return %res : i1
}

// -----

// Constrained integer (set) compared with ap.cmpi feeding an scf.if.
// CHECK-LABEL: func.func @sink_cmpi
// CHECK-NOT: ap.constrain
// CHECK: scf.if
func.func @sink_cmpi(%arg0: !ap.int) -> !ap.int {
  %c8 = ap.constant 8 : !ap.int
  %c16 = ap.constant 16 : !ap.int
  %c32 = ap.constant 32 : !ap.int
  %nc = ap.constrain %arg0, {%c8, %c16, %c32} : !ap.int
  %cmp = ap.cmpi eq, %nc, %c32 : (!ap.int, !ap.int)
  %r = scf.if %cmp -> !ap.int {
    scf.yield %c16 : !ap.int
  } else {
    scf.yield %nc : !ap.int
  }
  return %r : !ap.int
}
