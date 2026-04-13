// RUN: %sl-opt --dyn-monomorphize %s | FileCheck %s

// Original functions come first in output, then specialized clones at the end.

func.func @zeros(%N: index) -> !dyn.bits {
  %z = dyn.zeros %N : !dyn.bits
  return %z : !dyn.bits
}

// CHECK-LABEL: func.func @call_zeros
func.func @call_zeros() -> !dyn.bits {
  %c32 = arith.constant 32 : index
  // CHECK: call @zeros$32() : () -> !dyn.bits
  %r = func.call @zeros(%c32) : (index) -> !dyn.bits
  return %r : !dyn.bits
}

func.func @two_params(%N: index, %M: index, %x: !dyn.bits) -> !dyn.bits {
  %e = dyn.extract %x, %M, %N : !dyn.bits
  return %e : !dyn.bits
}

// CHECK-LABEL: func.func @call_two_params
func.func @call_two_params(%x: !dyn.bits) -> !dyn.bits {
  %c8 = arith.constant 8 : index
  %c4 = arith.constant 4 : index
  // CHECK: call @two_params$8_4(%{{.*}}) : (!dyn.bits) -> !dyn.bits
  %r = func.call @two_params(%c8, %c4, %x) : (index, index, !dyn.bits) -> !dyn.bits
  return %r : !dyn.bits
}

// Deduplication: two call sites with same constants produce one clone.
// CHECK-LABEL: func.func @dedup_caller
func.func @dedup_caller() -> (!dyn.bits, !dyn.bits) {
  %c32 = arith.constant 32 : index
  // CHECK: call @zeros$32
  %r1 = func.call @zeros(%c32) : (index) -> !dyn.bits
  // CHECK: call @zeros$32
  %r2 = func.call @zeros(%c32) : (index) -> !dyn.bits
  return %r1, %r2 : !dyn.bits, !dyn.bits
}

func.func @identity(%x: !dyn.bits) -> !dyn.bits {
  return %x : !dyn.bits
}

// StaticBits: dyn.bits param from dyn.from_static gets iN type in clone.
// CHECK-LABEL: func.func @call_identity
func.func @call_identity(%v: i16) -> i16 {
  %d = dyn.from_static %v : i16 -> !dyn.bits
  // CHECK: call @identity$i16_r16(%{{.*}}) : (i16) -> i16
  %r = func.call @identity(%d) : (!dyn.bits) -> !dyn.bits
  %s = dyn.to_static %r : !dyn.bits -> i16
  return %s : i16
}

// No-op: function with no specializable args.
func.func @dynamic(%x: !dyn.bits, %y: !dyn.bits) -> !dyn.bits {
  %r = dyn.add %x, %y : !dyn.bits
  return %r : !dyn.bits
}

// CHECK-LABEL: func.func @call_dynamic
func.func @call_dynamic(%a: !dyn.bits, %b: !dyn.bits) -> !dyn.bits {
  // CHECK: call @dynamic(%{{.*}}, %{{.*}}) : (!dyn.bits, !dyn.bits) -> !dyn.bits
  %r = func.call @dynamic(%a, %b) : (!dyn.bits, !dyn.bits) -> !dyn.bits
  return %r : !dyn.bits
}

func.func @mixed(%N: index, %x: !dyn.bits) -> !dyn.bits {
  %z = dyn.zeros %N : !dyn.bits
  %r = dyn.add %x, %z : !dyn.bits
  return %r : !dyn.bits
}

// CHECK-LABEL: func.func @call_mixed
func.func @call_mixed(%x: !dyn.bits) -> !dyn.bits {
  %c4 = arith.constant 4 : index
  // CHECK: call @mixed$4(%{{.*}}) : (!dyn.bits) -> !dyn.bits
  %r = func.call @mixed(%c4, %x) : (index, !dyn.bits) -> !dyn.bits
  return %r : !dyn.bits
}

// Intra-function: scf.if yielding constant index. Canonicalization within
// monomorphize folds to arith.select + dyn.zeros.
// CHECK-LABEL: func.func @intra_mono
// CHECK: arith.select
// CHECK: dyn.zeros
func.func @intra_mono(%cond: i1) -> !dyn.bits {
  %n = scf.if %cond -> index {
    %c4 = arith.constant 4 : index
    scf.yield %c4 : index
  } else {
    %c8 = arith.constant 8 : index
    scf.yield %c8 : index
  }
  %z = dyn.zeros %n : !dyn.bits
  return %z : !dyn.bits
}

// Multiple different specializations of the same function.
// CHECK-LABEL: func.func @call_zeros_twice
func.func @call_zeros_twice() -> (!dyn.bits, !dyn.bits) {
  %c8 = arith.constant 8 : index
  %c16 = arith.constant 16 : index
  // CHECK: call @zeros$8
  %r1 = func.call @zeros(%c8) : (index) -> !dyn.bits
  // CHECK: call @zeros$16
  %r2 = func.call @zeros(%c16) : (index) -> !dyn.bits
  return %r1, %r2 : !dyn.bits, !dyn.bits
}

// Recursive function: clone calls itself, no infinite specialization.
func.func @recursive(%N: index, %x: !dyn.bits, %n: index) -> !dyn.bits {
  %c0 = arith.constant 0 : index
  %done = arith.cmpi eq, %n, %c0 : index
  %r = scf.if %done -> !dyn.bits {
    scf.yield %x : !dyn.bits
  } else {
    %c1 = arith.constant 1 : index
    %n1 = arith.subi %n, %c1 : index
    %z = dyn.zeros %N : !dyn.bits
    %y = dyn.add %x, %z : !dyn.bits
    %rec = func.call @recursive(%N, %y, %n1) : (index, !dyn.bits, index) -> !dyn.bits
    scf.yield %rec : !dyn.bits
  }
  return %r : !dyn.bits
}

// CHECK-LABEL: func.func @call_recursive
func.func @call_recursive(%x: !dyn.bits, %n: index) -> !dyn.bits {
  %c32 = arith.constant 32 : index
  // CHECK: call @recursive$32
  %r = func.call @recursive(%c32, %x, %n) : (index, !dyn.bits, index) -> !dyn.bits
  return %r : !dyn.bits
}

// Mixed-width returns: per-result return types from dyn.to_static at call site.
func.func @swap(%a: !dyn.bits, %b: !dyn.bits) -> (!dyn.bits, !dyn.bits) {
  return %b, %a : !dyn.bits, !dyn.bits
}

// CHECK-LABEL: func.func @call_swap
func.func @call_swap(%x: i16, %y: i32) -> (i32, i16) {
  %dx = dyn.from_static %x : i16 -> !dyn.bits
  %dy = dyn.from_static %y : i32 -> !dyn.bits
  // CHECK: call @swap$i16_i32_r32_r16(%{{.*}}, %{{.*}}) : (i16, i32) -> (i32, i16)
  %r0, %r1 = func.call @swap(%dx, %dy) : (!dyn.bits, !dyn.bits) -> (!dyn.bits, !dyn.bits)
  %s0 = dyn.to_static %r0 : !dyn.bits -> i32
  %s1 = dyn.to_static %r1 : !dyn.bits -> i16
  return %s0, %s1 : i32, i16
}

// Intra-function: scf.if yields both index and non-index results.
// Canonicalization within monomorphize folds the constant index to arith.select.
// CHECK-LABEL: func.func @mixed_yields
// CHECK: arith.select
// CHECK: scf.if
// CHECK: dyn.extract
func.func @mixed_yields(%cond: i1, %x: !dyn.bits) -> !dyn.bits {
  %n, %y = scf.if %cond -> (index, !dyn.bits) {
    %c4 = arith.constant 4 : index
    scf.yield %c4, %x : index, !dyn.bits
  } else {
    %c8 = arith.constant 8 : index
    %z = dyn.zeros %c8 : !dyn.bits
    scf.yield %c8, %z : index, !dyn.bits
  }
  %r = dyn.extract %y, %n, %n : !dyn.bits
  return %r : !dyn.bits
}

// Intra-function: dependent ops use values from before the scf.if.
// Canonicalization folds the constant index to arith.select, then the
// dyn.extract uses the select result directly.
// CHECK-LABEL: func.func @uses_pre_if_values
// CHECK: arith.select
// CHECK: dyn.extract
func.func @uses_pre_if_values(%cond: i1, %base: !dyn.bits) -> !dyn.bits {
  %c0 = arith.constant 0 : index
  %n = scf.if %cond -> index {
    %c4 = arith.constant 4 : index
    scf.yield %c4 : index
  } else {
    %c8 = arith.constant 8 : index
    scf.yield %c8 : index
  }
  %r = dyn.extract %base, %c0, %n : !dyn.bits
  return %r : !dyn.bits
}

// Intra-function: both yields are the same constant. Canonicalization
// folds the scf.if away entirely.
// CHECK-LABEL: func.func @same_constants
// CHECK-NOT: scf.if
// CHECK: dyn.zeros
// CHECK: return
func.func @same_constants(%cond: i1) -> !dyn.bits {
  %n = scf.if %cond -> index {
    %c4 = arith.constant 4 : index
    scf.yield %c4 : index
  } else {
    %c4 = arith.constant 4 : index
    scf.yield %c4 : index
  }
  %z = dyn.zeros %n : !dyn.bits
  return %z : !dyn.bits
}

// Inter-function: external function (declaration) is not specialized.
// CHECK-LABEL: func.func @call_external
// CHECK: call @external(
func.func private @external(index, !dyn.bits) -> !dyn.bits
func.func @call_external(%x: !dyn.bits) -> !dyn.bits {
  %c32 = arith.constant 32 : index
  %r = func.call @external(%c32, %x) : (index, !dyn.bits) -> !dyn.bits
  return %r : !dyn.bits
}

// Inter-function: dyn.bits return without to_static at call site.
// Return type stays !dyn.bits, only index param is specialized.
func.func @returns_dyn(%N: index) -> !dyn.bits {
  %z = dyn.zeros %N : !dyn.bits
  return %z : !dyn.bits
}
// CHECK-LABEL: func.func @call_returns_dyn_no_cast
// CHECK: call @returns_dyn$32() : () -> !dyn.bits
func.func @call_returns_dyn_no_cast() -> !dyn.bits {
  %c32 = arith.constant 32 : index
  %r = func.call @returns_dyn(%c32) : (index) -> !dyn.bits
  return %r : !dyn.bits
}

// Intra-function: scf.if yields !dyn.bits from dyn.from_static with different
// static widths. Dependent ops (dyn.extract) are sunk into each branch.
// CHECK-LABEL: func.func @intra_mono_dyn_bits
// CHECK-DAG: %[[C0:.*]] = arith.constant 0 : index
// CHECK-DAG: %[[C4:.*]] = arith.constant 4 : index
// CHECK: scf.if %{{.*}} -> (!dyn.bits)
// CHECK:   dyn.from_static %{{.*}} : i4
// CHECK:   dyn.extract %{{.*}}, %[[C0]], %[[C4]]
// CHECK:   scf.yield
// CHECK: } else {
// CHECK:   dyn.from_static %{{.*}} : i8
// CHECK:   dyn.extract %{{.*}}, %[[C0]], %[[C4]]
// CHECK:   scf.yield
func.func @intra_mono_dyn_bits(%cond: i1, %x4: i4, %x8: i8) -> !dyn.bits {
  %c0 = arith.constant 0 : index
  %c4 = arith.constant 4 : index
  %bv = scf.if %cond -> !dyn.bits {
    %d = dyn.from_static %x4 : i4 -> !dyn.bits
    scf.yield %d : !dyn.bits
  } else {
    %d = dyn.from_static %x8 : i8 -> !dyn.bits
    scf.yield %d : !dyn.bits
  }
  %r = dyn.extract %bv, %c0, %c4 : !dyn.bits
  return %r : !dyn.bits
}

// Intra-function: scf.if yields !dyn.bits from dyn.from_static, with
// dyn.to_static consumer sunk into branches, producing static i4 result.
// CHECK-LABEL: func.func @intra_mono_dyn_to_static
// CHECK: scf.if %{{.*}} -> (i4)
// CHECK:   dyn.from_static %{{.*}} : i4
// CHECK:   dyn.extract
// CHECK:   dyn.to_static {{.*}} -> i4
// CHECK:   scf.yield
// CHECK: } else {
// CHECK:   dyn.from_static %{{.*}} : i8
// CHECK:   dyn.extract
// CHECK:   dyn.to_static {{.*}} -> i4
// CHECK:   scf.yield
func.func @intra_mono_dyn_to_static(%cond: i1, %x4: i4, %x8: i8) -> i4 {
  %c0 = arith.constant 0 : index
  %c4 = arith.constant 4 : index
  %bv = scf.if %cond -> !dyn.bits {
    %d = dyn.from_static %x4 : i4 -> !dyn.bits
    scf.yield %d : !dyn.bits
  } else {
    %d = dyn.from_static %x8 : i8 -> !dyn.bits
    scf.yield %d : !dyn.bits
  }
  %r = dyn.extract %bv, %c0, %c4 : !dyn.bits
  %s = dyn.to_static %r : !dyn.bits -> i4
  return %s : i4
}

// Specialized clones appear at end of module (order depends on bottom-up
// call graph traversal).

// CHECK-LABEL: func.func private @returns_dyn$32
// CHECK-SAME: () -> !dyn.bits
// CHECK: arith.constant 32 : index

// CHECK-LABEL: func.func private @swap$i16_i32_r32_r16
// CHECK-SAME: (%{{.*}}: i16, %{{.*}}: i32) -> (i32, i16)
// CHECK: return %{{.*}}, %{{.*}} : i32, i16

// CHECK-LABEL: func.func private @zeros$8
// CHECK-SAME: () -> !dyn.bits

// CHECK-LABEL: func.func private @zeros$16
// CHECK-SAME: () -> !dyn.bits

// CHECK-LABEL: func.func private @mixed$4
// CHECK-SAME: (%{{.*}}: !dyn.bits) -> !dyn.bits
// CHECK: arith.constant 4 : index

// CHECK-LABEL: func.func private @identity$i16_r16
// CHECK-SAME: (%{{.*}}: i16) -> i16
// CHECK: return %{{.*}} : i16

// CHECK-LABEL: func.func private @zeros$32
// CHECK-SAME: () -> !dyn.bits
// CHECK: arith.constant 32 : index
// CHECK: dyn.zeros

// CHECK-LABEL: func.func private @two_params$8_4
// CHECK-SAME: (%{{.*}}: !dyn.bits) -> !dyn.bits

// CHECK-LABEL: func.func private @recursive$32
// CHECK-SAME: (%{{.*}}: !dyn.bits, %{{.*}}: index) -> !dyn.bits
// CHECK: arith.constant 32 : index
// CHECK: call @recursive$32
