// RUN: %sl-opt %s --verify-diagnostics | %sl-opt | FileCheck %s

// CHECK-LABEL: func.func @types
func.func @types(%a: !dyn.bits) {
  // CHECK: %arg0: !dyn.bits
  return
}

// CHECK-LABEL: func.func @constant
func.func @constant() -> !dyn.bits {
  // CHECK: %[[C:.+]] = dyn.constant dense<[1, 0, 1, 1]> : !dyn.bits
  %c = dyn.constant dense<[1, 0, 1, 1]> : !dyn.bits
  return %c : !dyn.bits
}

// CHECK-LABEL: func.func @constant_single_bit
func.func @constant_single_bit() -> !dyn.bits {
  // CHECK: %[[C:.+]] = dyn.constant dense<[1]> : !dyn.bits
  %c = dyn.constant dense<[1]> : !dyn.bits
  return %c : !dyn.bits
}

// CHECK-LABEL: func.func @constant_all_zeros
func.func @constant_all_zeros() -> !dyn.bits {
  // CHECK: %[[C:.+]] = dyn.constant dense<[0, 0, 0]> : !dyn.bits
  %c = dyn.constant dense<[0, 0, 0]> : !dyn.bits
  return %c : !dyn.bits
}

// CHECK-LABEL: func.func @zeros_ones_width
func.func @zeros_ones_width(%w: index) -> (index, !dyn.bits, !dyn.bits) {
  // CHECK: dyn.zeros %arg0 : !dyn.bits
  %z = dyn.zeros %w : !dyn.bits
  // CHECK: dyn.ones %arg0 : !dyn.bits
  %o = dyn.ones %w : !dyn.bits
  // CHECK: dyn.width %0 : index
  %ww = dyn.width %z : index
  return %ww, %z, %o : index, !dyn.bits, !dyn.bits
}

// CHECK-LABEL: func.func @arithmetic
func.func @arithmetic(%a: !dyn.bits, %b: !dyn.bits, %c: !dyn.bits) {
  // CHECK: dyn.add %arg0, %arg1 : !dyn.bits
  %0 = dyn.add %a, %b : !dyn.bits
  // CHECK: dyn.add %arg0, %arg1, %arg2 : !dyn.bits
  %1 = dyn.add %a, %b, %c : !dyn.bits
  // CHECK: dyn.mul %arg0, %arg1 : !dyn.bits
  %2 = dyn.mul %a, %b : !dyn.bits
  // CHECK: dyn.mul %arg0, %arg1, %arg2 : !dyn.bits
  %8 = dyn.mul %a, %b, %c : !dyn.bits
  // CHECK: dyn.sub %arg0, %arg1 : !dyn.bits
  %3 = dyn.sub %a, %b : !dyn.bits
  // CHECK: dyn.divu %arg0, %arg1 : !dyn.bits
  %4 = dyn.divu %a, %b : !dyn.bits
  // CHECK: dyn.divs %arg0, %arg1 : !dyn.bits
  %5 = dyn.divs %a, %b : !dyn.bits
  // CHECK: dyn.modu %arg0, %arg1 : !dyn.bits
  %6 = dyn.modu %a, %b : !dyn.bits
  // CHECK: dyn.mods %arg0, %arg1 : !dyn.bits
  %7 = dyn.mods %a, %b : !dyn.bits
  return
}

// CHECK-LABEL: func.func @bitwise
func.func @bitwise(%a: !dyn.bits, %b: !dyn.bits, %c: !dyn.bits) {
  // CHECK: dyn.and %arg0, %arg1 : !dyn.bits
  %0 = dyn.and %a, %b : !dyn.bits
  // CHECK: dyn.and %arg0, %arg1, %arg2 : !dyn.bits
  %1 = dyn.and %a, %b, %c : !dyn.bits
  // CHECK: dyn.or %arg0, %arg1 : !dyn.bits
  %2 = dyn.or %a, %b : !dyn.bits
  // CHECK: dyn.or %arg0, %arg1, %arg2 : !dyn.bits
  %3 = dyn.or %a, %b, %c : !dyn.bits
  // CHECK: dyn.xor %arg0, %arg1 : !dyn.bits
  %4 = dyn.xor %a, %b : !dyn.bits
  // CHECK: dyn.xor %arg0, %arg1, %arg2 : !dyn.bits
  %5 = dyn.xor %a, %b, %c : !dyn.bits
  // CHECK: dyn.not %arg0 : !dyn.bits
  %6 = dyn.not %a : !dyn.bits
  return
}

// CHECK-LABEL: func.func @shifts
func.func @shifts(%bv: !dyn.bits, %amt: index) {
  // CHECK: dyn.shl %arg0, %arg1 : !dyn.bits
  %0 = dyn.shl %bv, %amt : !dyn.bits
  // CHECK: dyn.lshr %arg0, %arg1 : !dyn.bits
  %1 = dyn.lshr %bv, %amt : !dyn.bits
  // CHECK: dyn.ashr %arg0, %arg1 : !dyn.bits
  %2 = dyn.ashr %bv, %amt : !dyn.bits
  return
}

// CHECK-LABEL: func.func @icmp
func.func @icmp(%a: !dyn.bits, %b: !dyn.bits) {
  // CHECK: dyn.icmp eq %arg0, %arg1 : !dyn.bits
  %0 = dyn.icmp eq %a, %b : !dyn.bits
  // CHECK: dyn.icmp ne %arg0, %arg1 : !dyn.bits
  %1 = dyn.icmp ne %a, %b : !dyn.bits
  // CHECK: dyn.icmp ult %arg0, %arg1 : !dyn.bits
  %2 = dyn.icmp ult %a, %b : !dyn.bits
  // CHECK: dyn.icmp ule %arg0, %arg1 : !dyn.bits
  %3 = dyn.icmp ule %a, %b : !dyn.bits
  // CHECK: dyn.icmp ugt %arg0, %arg1 : !dyn.bits
  %4 = dyn.icmp ugt %a, %b : !dyn.bits
  // CHECK: dyn.icmp uge %arg0, %arg1 : !dyn.bits
  %5 = dyn.icmp uge %a, %b : !dyn.bits
  // CHECK: dyn.icmp slt %arg0, %arg1 : !dyn.bits
  %6 = dyn.icmp slt %a, %b : !dyn.bits
  // CHECK: dyn.icmp sle %arg0, %arg1 : !dyn.bits
  %7 = dyn.icmp sle %a, %b : !dyn.bits
  // CHECK: dyn.icmp sgt %arg0, %arg1 : !dyn.bits
  %8 = dyn.icmp sgt %a, %b : !dyn.bits
  // CHECK: dyn.icmp sge %arg0, %arg1 : !dyn.bits
  %9 = dyn.icmp sge %a, %b : !dyn.bits
  return
}

// CHECK-LABEL: func.func @bit_manipulation
func.func @bit_manipulation(%bv: !dyn.bits, %off: index, %len: index,
                            %val: !dyn.bits, %cnt: index) {
  // CHECK: dyn.extract %arg0, %arg1, %arg2 : !dyn.bits
  %0 = dyn.extract %bv, %off, %len : !dyn.bits
  // CHECK: dyn.inject %arg0, %arg1, %arg3 : !dyn.bits
  %1 = dyn.inject %bv, %off, %val : !dyn.bits
  // CHECK: dyn.concat %arg0, %arg3 : !dyn.bits
  %2 = dyn.concat %bv, %val : !dyn.bits
  // CHECK: dyn.concat %arg0, %arg3, %arg0 : !dyn.bits
  %6 = dyn.concat %bv, %val, %bv : !dyn.bits
  // CHECK: dyn.replicate %arg0, %arg4 : !dyn.bits
  %3 = dyn.replicate %bv, %cnt : !dyn.bits
  // CHECK: dyn.reverse %arg0 : !dyn.bits
  %4 = dyn.reverse %bv : !dyn.bits
  // CHECK: dyn.parity %arg0 : i1
  %5 = dyn.parity %bv : i1
  return
}

// CHECK-LABEL: func.func @size_changes
func.func @size_changes(%bv: !dyn.bits, %w: index) {
  // CHECK: dyn.zext %arg0, %arg1 : !dyn.bits
  %0 = dyn.zext %bv, %w : !dyn.bits
  // CHECK: dyn.sext %arg0, %arg1 : !dyn.bits
  %1 = dyn.sext %bv, %w : !dyn.bits
  // CHECK: dyn.trunc %arg0, %arg1 : !dyn.bits
  %2 = dyn.trunc %bv, %w : !dyn.bits
  return
}

// CHECK-LABEL: func.func @static_conversions
func.func @static_conversions(%bv: !dyn.bits, %hw: i32) {
  // CHECK: dyn.from_static %arg1 : i32 -> !dyn.bits
  %0 = dyn.from_static %hw : i32 -> !dyn.bits
  // CHECK: dyn.to_static %arg0 : !dyn.bits -> i32
  %1 = dyn.to_static %bv : !dyn.bits -> i32
  return
}

// CHECK-LABEL: func.func @ap_conversions
func.func @ap_conversions(%bv: !dyn.bits, %ai: !ap.int, %w: index) {
  // CHECK: dyn.from_int %arg1, %arg2 : (!ap.int, index) -> !dyn.bits
  %0 = dyn.from_int %ai, %w : (!ap.int, index) -> !dyn.bits
  // CHECK: dyn.to_uint %arg0 : !dyn.bits -> !ap.int
  %1 = dyn.to_uint %bv : !dyn.bits -> !ap.int
  // CHECK: dyn.to_sint %arg0 : !dyn.bits -> !ap.int
  %2 = dyn.to_sint %bv : !dyn.bits -> !ap.int
  return
}

// CHECK-LABEL: func.func @ap_conversions_constrained
func.func @ap_conversions_constrained(%bv: !dyn.bits, %ai: !ap.int<0 to 255>,
                                      %w: index) {
  // CHECK: dyn.from_int %arg1, %arg2 : (!ap.int<0 to 255>, index) -> !dyn.bits
  %0 = dyn.from_int %ai, %w : (!ap.int<0 to 255>, index) -> !dyn.bits
  // CHECK: dyn.to_uint %arg0 : !dyn.bits -> !ap.int<0 to 255>
  %1 = dyn.to_uint %bv : !dyn.bits -> !ap.int<0 to 255>
  return
}
