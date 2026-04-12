// RUN: %sl-opt --canonicalize %s | FileCheck %s

// to_static(from_static(%x)) folds when widths match.
// CHECK-LABEL: func.func @fold_to_from
// CHECK-SAME: (%[[X:.*]]: i32)
// CHECK-NEXT: return %[[X]] : i32
func.func @fold_to_from(%x: i32) -> i32 {
  %d = dyn.from_static %x : i32 -> !dyn.bits
  %s = dyn.to_static %d : !dyn.bits -> i32
  return %s : i32
}

// from_static(to_static(%x)) folds unconditionally.
// CHECK-LABEL: func.func @fold_from_to
// CHECK-SAME: (%[[X:.*]]: !dyn.bits)
// CHECK-NEXT: return %[[X]] : !dyn.bits
func.func @fold_from_to(%x: !dyn.bits) -> !dyn.bits {
  %s = dyn.to_static %x : !dyn.bits -> i32
  %d = dyn.from_static %s : i32 -> !dyn.bits
  return %d : !dyn.bits
}

// No fold when to_static targets a different width than from_static produced.
// CHECK-LABEL: func.func @no_fold_width_mismatch
// CHECK: dyn.from_static
// CHECK: dyn.to_static
func.func @no_fold_width_mismatch(%x: i16) -> i32 {
  %d = dyn.from_static %x : i16 -> !dyn.bits
  %s = dyn.to_static %d : !dyn.bits -> i32
  return %s : i32
}

// Chain: to_static(from_static(to_static(from_static(%x)))) -> %x
// CHECK-LABEL: func.func @fold_chain
// CHECK-SAME: (%[[X:.*]]: i32)
// CHECK-NEXT: return %[[X]] : i32
func.func @fold_chain(%x: i32) -> i32 {
  %d1 = dyn.from_static %x : i32 -> !dyn.bits
  %s1 = dyn.to_static %d1 : !dyn.bits -> i32
  %d2 = dyn.from_static %s1 : i32 -> !dyn.bits
  %s2 = dyn.to_static %d2 : !dyn.bits -> i32
  return %s2 : i32
}
