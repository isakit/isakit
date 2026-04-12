// RUN: %sl-opt --dyn-to-comb %s | FileCheck %s

// CHECK-LABEL: func.func @from_to_static
func.func @from_to_static(%v: i32) -> i32 {
  %0 = dyn.from_static %v : i32 -> !dyn.bits
  %1 = dyn.to_static %0 : !dyn.bits -> i32
  // CHECK-NOT: dyn
  // CHECK: return %arg0 : i32
  return %1 : i32
}

// CHECK-LABEL: func.func @constant
func.func @constant() -> i4 {
  // 1011 binary = 11 decimal
  %0 = dyn.constant dense<[1, 0, 1, 1]> : !dyn.bits
  %1 = dyn.to_static %0 : !dyn.bits -> i4
  // CHECK: %[[C:.+]] = arith.constant -5 : i4
  // CHECK: return %[[C]]
  return %1 : i4
}

// CHECK-LABEL: func.func @zeros
func.func @zeros() -> i8 {
  %c8 = arith.constant 8 : index
  %0 = dyn.zeros %c8 : !dyn.bits
  %1 = dyn.to_static %0 : !dyn.bits -> i8
  // CHECK: %[[Z:.+]] = arith.constant 0 : i8
  // CHECK: return %[[Z]]
  return %1 : i8
}

// CHECK-LABEL: func.func @ones
func.func @ones() -> i8 {
  %c8 = arith.constant 8 : index
  %0 = dyn.ones %c8 : !dyn.bits
  %1 = dyn.to_static %0 : !dyn.bits -> i8
  // CHECK: %[[O:.+]] = arith.constant -1 : i8
  // CHECK: return %[[O]]
  return %1 : i8
}

// CHECK-LABEL: func.func @width
func.func @width(%v: i32) -> index {
  %0 = dyn.from_static %v : i32 -> !dyn.bits
  %1 = dyn.width %0 : index
  // CHECK: %[[W:.+]] = arith.constant 32 : index
  // CHECK: return %[[W]]
  return %1 : index
}

// CHECK-LABEL: func.func @add
func.func @add(%a: i32, %b: i32) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.from_static %b : i32 -> !dyn.bits
  %2 = dyn.add %0, %1 : !dyn.bits
  %3 = dyn.to_static %2 : !dyn.bits -> i32
  // CHECK: %[[R:.+]] = comb.add %arg0, %arg1 : i32
  // CHECK: return %[[R]]
  return %3 : i32
}

// CHECK-LABEL: func.func @sub
func.func @sub(%a: i32, %b: i32) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.from_static %b : i32 -> !dyn.bits
  %2 = dyn.sub %0, %1 : !dyn.bits
  %3 = dyn.to_static %2 : !dyn.bits -> i32
  // CHECK: %[[R:.+]] = comb.sub %arg0, %arg1 : i32
  // CHECK: return %[[R]]
  return %3 : i32
}

// CHECK-LABEL: func.func @bitwise
func.func @bitwise(%a: i16, %b: i16) -> i16 {
  %0 = dyn.from_static %a : i16 -> !dyn.bits
  %1 = dyn.from_static %b : i16 -> !dyn.bits
  %2 = dyn.and %0, %1 : !dyn.bits
  %3 = dyn.or %2, %0 : !dyn.bits
  %4 = dyn.xor %3, %1 : !dyn.bits
  %5 = dyn.not %4 : !dyn.bits
  %6 = dyn.to_static %5 : !dyn.bits -> i16
  // CHECK-NOT: dyn
  // CHECK: comb.and %arg0, %arg1
  // CHECK: comb.or
  // CHECK: comb.xor
  // CHECK: comb.xor
  return %6 : i16
}

// CHECK-LABEL: func.func @shifts
func.func @shifts(%a: i32, %amt: index) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.shl %0, %amt : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i32
  // CHECK: %[[AMT:.+]] = arith.index_castui %arg1 : index to i32
  // CHECK: %[[R:.+]] = comb.shl %arg0, %[[AMT]] : i32
  // CHECK: return %[[R]]
  return %2 : i32
}

// CHECK-LABEL: func.func @lshr
func.func @lshr(%a: i32, %amt: index) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.lshr %0, %amt : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i32
  // CHECK: comb.shru
  return %2 : i32
}

// CHECK-LABEL: func.func @ashr
func.func @ashr(%a: i32, %amt: index) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.ashr %0, %amt : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i32
  // CHECK: comb.shrs
  return %2 : i32
}

// CHECK-LABEL: func.func @icmp
func.func @icmp(%a: i32, %b: i32) -> i1 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.from_static %b : i32 -> !dyn.bits
  %2 = dyn.icmp ult %0, %1 : !dyn.bits
  // CHECK: %[[R:.+]] = comb.icmp ult %arg0, %arg1 : i32
  // CHECK: return %[[R]]
  return %2 : i1
}

// CHECK-LABEL: func.func @extract
func.func @extract(%a: i32) -> i8 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %c4 = arith.constant 4 : index
  %c8 = arith.constant 8 : index
  %1 = dyn.extract %0, %c4, %c8 : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i8
  // CHECK: %[[R:.+]] = comb.extract %arg0 from 4 : (i32) -> i8
  // CHECK: return %[[R]]
  return %2 : i8
}

// CHECK-LABEL: func.func @inject
func.func @inject(%a: i8, %b: i4) -> i8 {
  %0 = dyn.from_static %a : i8 -> !dyn.bits
  %1 = dyn.from_static %b : i4 -> !dyn.bits
  %c2 = arith.constant 2 : index
  %2 = dyn.inject %0, %c2, %1 : !dyn.bits
  %3 = dyn.to_static %2 : !dyn.bits -> i8
  // CHECK-NOT: dyn
  return %3 : i8
}

// CHECK-LABEL: func.func @concat
func.func @concat(%hi: i16, %lo: i16) -> i32 {
  %0 = dyn.from_static %hi : i16 -> !dyn.bits
  %1 = dyn.from_static %lo : i16 -> !dyn.bits
  %2 = dyn.concat %0, %1 : !dyn.bits
  %3 = dyn.to_static %2 : !dyn.bits -> i32
  // CHECK: %[[R:.+]] = comb.concat %arg0, %arg1 : i16, i16
  // CHECK: return %[[R]]
  return %3 : i32
}

// CHECK-LABEL: func.func @replicate
func.func @replicate(%a: i8) -> i32 {
  %0 = dyn.from_static %a : i8 -> !dyn.bits
  %c4 = arith.constant 4 : index
  %1 = dyn.replicate %0, %c4 : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i32
  // CHECK: %[[R:.+]] = comb.replicate %arg0 : (i8) -> i32
  // CHECK: return %[[R]]
  return %2 : i32
}

// CHECK-LABEL: func.func @parity
func.func @parity(%a: i32) -> i1 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.parity %0 : i1
  // CHECK: %[[R:.+]] = comb.parity %arg0 : i32
  // CHECK: return %[[R]]
  return %1 : i1
}

// CHECK-LABEL: func.func @zext
func.func @zext(%a: i16) -> i32 {
  %0 = dyn.from_static %a : i16 -> !dyn.bits
  %c32 = arith.constant 32 : index
  %1 = dyn.zext %0, %c32 : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i32
  // CHECK-NOT: dyn
  return %2 : i32
}

// CHECK-LABEL: func.func @trunc
func.func @trunc(%a: i32) -> i16 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %c16 = arith.constant 16 : index
  %1 = dyn.trunc %0, %c16 : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i16
  // CHECK: %[[R:.+]] = comb.extract %arg0 from 0 : (i32) -> i16
  // CHECK: return %[[R]]
  return %2 : i16
}

// CHECK-LABEL: func.func @sext
func.func @sext(%a: i16) -> i32 {
  %0 = dyn.from_static %a : i16 -> !dyn.bits
  %c32 = arith.constant 32 : index
  %1 = dyn.sext %0, %c32 : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i32
  // CHECK-NOT: dyn
  return %2 : i32
}

// CHECK-LABEL: func.func @reverse
func.func @reverse(%a: i4) -> i4 {
  %0 = dyn.from_static %a : i4 -> !dyn.bits
  %1 = dyn.reverse %0 : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i4
  // CHECK-NOT: dyn
  // CHECK: comb.extract
  // CHECK: comb.concat
  return %2 : i4
}

// CHECK-LABEL: func.func @mul
func.func @mul(%a: i32, %b: i32) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.from_static %b : i32 -> !dyn.bits
  %2 = dyn.mul %0, %1 : !dyn.bits
  %3 = dyn.to_static %2 : !dyn.bits -> i32
  // CHECK: %[[R:.+]] = comb.mul %arg0, %arg1 : i32
  // CHECK: return %[[R]]
  return %3 : i32
}

// CHECK-LABEL: func.func @div_mod
func.func @div_mod(%a: i32, %b: i32) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.from_static %b : i32 -> !dyn.bits
  %2 = dyn.divu %0, %1 : !dyn.bits
  %3 = dyn.mods %2, %1 : !dyn.bits
  %4 = dyn.to_static %3 : !dyn.bits -> i32
  // CHECK-NOT: dyn
  // CHECK: comb.divu
  // CHECK: comb.mods
  return %4 : i32
}

// CHECK-LABEL: func.func @variadic_three
func.func @variadic_three(%a: i32, %b: i32, %c: i32) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.from_static %b : i32 -> !dyn.bits
  %2 = dyn.from_static %c : i32 -> !dyn.bits
  %3 = dyn.add %0, %1, %2 : !dyn.bits
  %4 = dyn.to_static %3 : !dyn.bits -> i32
  // CHECK: %[[R:.+]] = comb.add %arg0, %arg1, %arg2 : i32
  // CHECK: return %[[R]]
  return %4 : i32
}

// CHECK-LABEL: func.func @chain
// Verify multi-hop conversion through a chain of ops.
func.func @chain(%a: i32, %b: i32) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.from_static %b : i32 -> !dyn.bits
  %2 = dyn.add %0, %1 : !dyn.bits
  %3 = dyn.sub %2, %0 : !dyn.bits
  %4 = dyn.to_static %3 : !dyn.bits -> i32
  // CHECK-NOT: dyn
  // CHECK: %[[ADD:.+]] = comb.add %arg0, %arg1 : i32
  // CHECK: %[[SUB:.+]] = comb.sub %[[ADD]], %arg0 : i32
  // CHECK: return %[[SUB]]
  return %4 : i32
}

// CHECK-LABEL: func.func @partial
// Dynamic operand prevents conversion; from_static is re-materialized.
func.func @partial(%a: i32, %dyn: !dyn.bits) -> !dyn.bits {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.add %0, %dyn : !dyn.bits
  // CHECK: dyn.from_static %arg0 : i32 -> !dyn.bits
  // CHECK: dyn.add
  return %1 : !dyn.bits
}

// Edge cases

// CHECK-LABEL: func.func @boundary_mixed_uses
// from_static used by both a lowered op and an unlowerable op.
func.func @boundary_mixed_uses(%a: i32, %w: index) -> (i32, !dyn.bits) {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.not %0 : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i32
  // to_uint cannot be lowered; from_static must be re-materialized for it.
  %3 = dyn.to_uint %0 : !dyn.bits -> !ap.int
  %4 = dyn.from_int %3, %w : (!ap.int, index) -> !dyn.bits
  // CHECK-NOT: dyn.not
  // CHECK: dyn.from_static %arg0 : i32 -> !dyn.bits
  // CHECK: dyn.to_uint
  return %2, %4 : i32, !dyn.bits
}

// CHECK-LABEL: func.func @i1_width
func.func @i1_width(%a: i1, %b: i1) -> i1 {
  %0 = dyn.from_static %a : i1 -> !dyn.bits
  %1 = dyn.from_static %b : i1 -> !dyn.bits
  %2 = dyn.and %0, %1 : !dyn.bits
  %3 = dyn.to_static %2 : !dyn.bits -> i1
  // CHECK: %[[R:.+]] = comb.and %arg0, %arg1 : i1
  // CHECK: return %[[R]]
  return %3 : i1
}

// CHECK-LABEL: func.func @dynamic_width_not_lowered
// zeros/ones with non-constant width must remain.
func.func @dynamic_width_not_lowered(%w: index) -> !dyn.bits {
  %0 = dyn.zeros %w : !dyn.bits
  // CHECK: dyn.zeros %arg0 : !dyn.bits
  return %0 : !dyn.bits
}

// CHECK-LABEL: func.func @dynamic_extract_not_lowered
func.func @dynamic_extract_not_lowered(%a: i32, %off: index, %len: index) -> !dyn.bits {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.extract %0, %off, %len : !dyn.bits
  // CHECK: dyn.from_static
  // CHECK: dyn.extract
  return %1 : !dyn.bits
}

// CHECK-LABEL: func.func @no_dyn_ops
func.func @no_dyn_ops(%a: i32) -> i32 {
  // CHECK: return %arg0 : i32
  return %a : i32
}

// CHECK-LABEL: func.func @all_dynamic
func.func @all_dynamic(%a: !dyn.bits, %b: !dyn.bits) -> !dyn.bits {
  %0 = dyn.add %a, %b : !dyn.bits
  // CHECK: dyn.add %arg0, %arg1
  return %0 : !dyn.bits
}

// CHECK-LABEL: func.func @from_static_multi_use
// Single from_static feeding multiple lowered consumers.
func.func @from_static_multi_use(%a: i32) -> (i32, i32) {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.add %0, %0 : !dyn.bits
  %2 = dyn.not %0 : !dyn.bits
  %3 = dyn.to_static %1 : !dyn.bits -> i32
  %4 = dyn.to_static %2 : !dyn.bits -> i32
  // CHECK-NOT: dyn
  // CHECK-DAG: comb.add %arg0, %arg0
  // CHECK-DAG: comb.xor
  return %3, %4 : i32, i32
}

// CHECK-LABEL: func.func @concat_mixed_widths
func.func @concat_mixed_widths(%a: i8, %b: i16, %c: i8) -> i32 {
  %0 = dyn.from_static %a : i8 -> !dyn.bits
  %1 = dyn.from_static %b : i16 -> !dyn.bits
  %2 = dyn.from_static %c : i8 -> !dyn.bits
  %3 = dyn.concat %0, %1, %2 : !dyn.bits
  %4 = dyn.to_static %3 : !dyn.bits -> i32
  // CHECK: comb.concat %arg0, %arg1, %arg2 : i8, i16, i8
  return %4 : i32
}

// CHECK-LABEL: func.func @width_change_then_op
// zext widens, then add with another value of the wider width.
func.func @width_change_then_op(%a: i16, %b: i32) -> i32 {
  %0 = dyn.from_static %a : i16 -> !dyn.bits
  %1 = dyn.from_static %b : i32 -> !dyn.bits
  %c32 = arith.constant 32 : index
  %2 = dyn.zext %0, %c32 : !dyn.bits
  %3 = dyn.add %2, %1 : !dyn.bits
  %4 = dyn.to_static %3 : !dyn.bits -> i32
  // CHECK-NOT: dyn
  return %4 : i32
}

// CHECK-LABEL: func.func @inject_at_zero
func.func @inject_at_zero(%a: i8, %b: i4) -> i8 {
  %0 = dyn.from_static %a : i8 -> !dyn.bits
  %1 = dyn.from_static %b : i4 -> !dyn.bits
  %c0 = arith.constant 0 : index
  %2 = dyn.inject %0, %c0, %1 : !dyn.bits
  %3 = dyn.to_static %2 : !dyn.bits -> i8
  // CHECK-NOT: dyn
  return %3 : i8
}

// CHECK-LABEL: func.func @inject_at_top
func.func @inject_at_top(%a: i8, %b: i4) -> i8 {
  %0 = dyn.from_static %a : i8 -> !dyn.bits
  %1 = dyn.from_static %b : i4 -> !dyn.bits
  %c4 = arith.constant 4 : index
  %2 = dyn.inject %0, %c4, %1 : !dyn.bits
  %3 = dyn.to_static %2 : !dyn.bits -> i8
  // CHECK-NOT: dyn
  return %3 : i8
}

// CHECK-LABEL: func.func @concat_single
func.func @concat_single(%a: i32) -> i32 {
  %0 = dyn.from_static %a : i32 -> !dyn.bits
  %1 = dyn.concat %0 : !dyn.bits
  %2 = dyn.to_static %1 : !dyn.bits -> i32
  // CHECK-NOT: dyn
  // CHECK: return %arg0 : i32
  return %2 : i32
}
