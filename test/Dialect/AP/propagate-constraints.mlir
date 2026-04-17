// RUN: %sl-opt --ap-propagate-constraints --canonicalize %s | FileCheck %s

// Addition: [0, 255] + [0, 255] -> [0, 510].
// CHECK-LABEL: func.func @addi
// CHECK-DAG: %[[C0:.*]] = ap.constant 0
// CHECK-DAG: %[[C510:.*]] = ap.constant 510
// CHECK: ap.addi
// CHECK: ap.constrain %{{.*}}, [%[[C0]], %[[C510]]] : !ap.int
func.func @addi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %sum = ap.addi %ac, %bc : (!ap.int, !ap.int) -> !ap.int
  return %sum : !ap.int
}

// Subtraction: [0, 10] - [0, 5] -> [-5, 10].
// CHECK-LABEL: func.func @subi
// CHECK-DAG: %[[LO:.*]] = ap.constant -5
// CHECK-DAG: %[[HI:.*]] = ap.constant 10
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @subi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %c5 = ap.constant 5 : !ap.int
  %ac = ap.constrain %a, [%c0, %c10] : !ap.int
  %bc = ap.constrain %b, [%c0, %c5] : !ap.int
  %diff = ap.subi %ac, %bc : (!ap.int, !ap.int) -> !ap.int
  return %diff : !ap.int
}

// Negation: negi([0, 255]) -> [-255, 0].
// CHECK-LABEL: func.func @negi
// CHECK-DAG: %[[LO:.*]] = ap.constant -255
// CHECK-DAG: %[[HI:.*]] = ap.constant 0
// CHECK: ap.negi
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @negi(%a: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %neg = ap.negi %ac : (!ap.int) -> !ap.int
  return %neg : !ap.int
}

// Absolute value: absi([-10, 5]) -> [0, 10].
// CHECK-LABEL: func.func @absi
// CHECK-DAG: %[[LO:.*]] = ap.constant 0
// CHECK-DAG: %[[HI:.*]] = ap.constant 10
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @absi(%a: !ap.int) -> !ap.int {
  %cn10 = ap.constant -10 : !ap.int
  %c5 = ap.constant 5 : !ap.int
  %ac = ap.constrain %a, [%cn10, %c5] : !ap.int
  %abs = ap.absi %ac : (!ap.int) -> !ap.int
  return %abs : !ap.int
}

// extsi(i8) -> [-128, 127].
// CHECK-LABEL: func.func @extsi
// CHECK-DAG: %[[LO:.*]] = ap.constant -128
// CHECK-DAG: %[[HI:.*]] = ap.constant 127
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @extsi(%x: i8) -> !ap.int {
  %e = ap.extsi %x : i8 -> !ap.int
  return %e : !ap.int
}

// extui(i8) -> [0, 255].
// CHECK-LABEL: func.func @extui
// CHECK-DAG: %[[LO:.*]] = ap.constant 0
// CHECK-DAG: %[[HI:.*]] = ap.constant 255
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @extui(%x: i8) -> !ap.int {
  %e = ap.extui %x : i8 -> !ap.int
  return %e : !ap.int
}

// Chained: addi([0,10], [0,10]) -> [0,20], then negi -> [-20, 0].
// CHECK-LABEL: func.func @chain
// CHECK-DAG: %[[LO:.*]] = ap.constant -20
// CHECK-DAG: %[[HI:.*]] = ap.constant 0
// CHECK: ap.negi
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @chain(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %ac = ap.constrain %a, [%c0, %c10] : !ap.int
  %bc = ap.constrain %b, [%c0, %c10] : !ap.int
  %sum = ap.addi %ac, %bc : (!ap.int, !ap.int) -> !ap.int
  %neg = ap.negi %sum : (!ap.int) -> !ap.int
  return %neg : !ap.int
}

// Mini: mini([0, 10], [5, 20]) -> [0, 10].
// CHECK-LABEL: func.func @mini
// CHECK-DAG: %[[LO:.*]] = ap.constant 0
// CHECK-DAG: %[[HI:.*]] = ap.constant 10
// CHECK: ap.mini
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @mini(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c5 = ap.constant 5 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %c20 = ap.constant 20 : !ap.int
  %ac = ap.constrain %a, [%c0, %c10] : !ap.int
  %bc = ap.constrain %b, [%c5, %c20] : !ap.int
  %m = ap.mini %ac, %bc : (!ap.int, !ap.int) -> !ap.int
  return %m : !ap.int
}

// No propagation: unconstrained input.
// CHECK-LABEL: func.func @unconstrained
// CHECK: ap.addi
// CHECK-NOT: ap.constrain
func.func @unconstrained(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %sum = ap.addi %a, %b : (!ap.int, !ap.int) -> !ap.int
  return %sum : !ap.int
}

// No propagation: only one input constrained.
// CHECK-LABEL: func.func @partial
// CHECK: ap.addi
// CHECK-NOT: ap.constrain %{{.*}}, [
func.func @partial(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %ac = ap.constrain %a, [%c0, %c10] : !ap.int
  %sum = ap.addi %ac, %b : (!ap.int, !ap.int) -> !ap.int
  return %sum : !ap.int
}

// Modulo: modi(_, [1, 10]) -> [0, 9].
// CHECK-LABEL: func.func @modi
// CHECK-DAG: %[[LO:.*]] = ap.constant 0
// CHECK-DAG: %[[HI:.*]] = ap.constant 9
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @modi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c1 = ap.constant 1 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %bc = ap.constrain %b, [%c1, %c10] : !ap.int
  %m = ap.modi %a, %bc : (!ap.int, !ap.int) -> !ap.int
  return %m : !ap.int
}

// Bitvector: same-width binary op.
// CHECK-LABEL: func.func @bits_add
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.add
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_add(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %bc = ap.bits.constrain %b, %c32 : !ap.bits
  %sum = ap.bits.add %ac, %bc : !ap.bits
  return %sum : !ap.bits
}

// Bitvector: bitwise not.
// CHECK-LABEL: func.func @bits_not
// CHECK: %[[C16:.*]] = arith.constant 16 : index
// CHECK: ap.bits.not
// CHECK: ap.bits.constrain %{{.*}}, %[[C16]] : !ap.bits
func.func @bits_not(%a: !ap.bits) -> !ap.bits {
  %c16 = arith.constant 16 : index
  %ac = ap.bits.constrain %a, %c16 : !ap.bits
  %neg = ap.bits.not %ac : !ap.bits
  return %neg : !ap.bits
}

// Bitvector: shift preserves bv width.
// CHECK-LABEL: func.func @bits_shl
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.shl
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_shl(%a: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %c4 = arith.constant 4 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %shifted = ap.bits.shl %ac, %c4 : !ap.bits
  return %shifted : !ap.bits
}

// Bitvector: extract width is the length operand.
// CHECK-LABEL: func.func @bits_extract
// CHECK: %[[C8:.*]] = arith.constant 8 : index
// CHECK: ap.bits.extract
// CHECK: ap.bits.constrain %{{.*}}, %[[C8]] : !ap.bits
func.func @bits_extract(%a: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %c16 = arith.constant 16 : index
  %c8 = arith.constant 8 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %ext = ap.bits.extract %ac, %c16, %c8 : !ap.bits
  return %ext : !ap.bits
}

// Bitvector: concat sums widths.
// CHECK-LABEL: func.func @bits_concat
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.concat
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_concat(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %c11 = arith.constant 11 : index
  %c21 = arith.constant 21 : index
  %ac = ap.bits.constrain %a, %c11 : !ap.bits
  %bc = ap.bits.constrain %b, %c21 : !ap.bits
  %cat = ap.bits.concat %ac, %bc : !ap.bits
  return %cat : !ap.bits
}

// Bitvector: replicate multiplies width.
// CHECK-LABEL: func.func @bits_replicate
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.replicate
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_replicate(%a: !ap.bits) -> !ap.bits {
  %c8 = arith.constant 8 : index
  %c4 = arith.constant 4 : index
  %ac = ap.bits.constrain %a, %c8 : !ap.bits
  %rep = ap.bits.replicate %ac, %c4 : !ap.bits
  return %rep : !ap.bits
}

// Bitvector: zext width is the target operand.
// CHECK-LABEL: func.func @bits_zext
// CHECK: %[[C64:.*]] = arith.constant 64 : index
// CHECK: ap.bits.zext
// CHECK: ap.bits.constrain %{{.*}}, %[[C64]] : !ap.bits
func.func @bits_zext(%a: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %c64 = arith.constant 64 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %ext = ap.bits.zext %ac, %c64 : !ap.bits
  return %ext : !ap.bits
}

// Bitvector: from_static iN -> width N.
// CHECK-LABEL: func.func @bits_from_static
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.from_static
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_from_static(%v: i32) -> !ap.bits {
  %bv = ap.bits.from_static %v : i32 -> !ap.bits
  return %bv : !ap.bits
}

// Bitvector: from_int width is the width operand.
// CHECK-LABEL: func.func @bits_from_int
// CHECK: %[[C16:.*]] = arith.constant 16 : index
// CHECK: ap.bits.from_int
// CHECK: ap.bits.constrain %{{.*}}, %[[C16]] : !ap.bits
func.func @bits_from_int(%v: !ap.int) -> !ap.bits {
  %c16 = arith.constant 16 : index
  %bv = ap.bits.from_int %v, %c16 : (!ap.int, index) -> !ap.bits
  return %bv : !ap.bits
}

// Bitvector: zeros width is the width operand.
// CHECK-LABEL: func.func @bits_zeros
// CHECK: %[[C64:.*]] = arith.constant 64 : index
// CHECK: ap.bits.zeros
// CHECK: ap.bits.constrain %{{.*}}, %[[C64]] : !ap.bits
func.func @bits_zeros() -> !ap.bits {
  %c64 = arith.constant 64 : index
  %bv = ap.bits.zeros %c64 : !ap.bits
  return %bv : !ap.bits
}

// Conversion: to_uint with width 8 -> [0, 255].
// CHECK-LABEL: func.func @bits_to_uint
// CHECK-DAG: %[[LO:.*]] = ap.constant 0
// CHECK-DAG: %[[HI:.*]] = ap.constant 255
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @bits_to_uint(%a: !ap.bits) -> !ap.int {
  %c8 = arith.constant 8 : index
  %ac = ap.bits.constrain %a, %c8 : !ap.bits
  %v = ap.bits.to_uint %ac : !ap.bits -> !ap.int
  return %v : !ap.int
}

// Conversion: to_sint with width 8 -> [-128, 127].
// CHECK-LABEL: func.func @bits_to_sint
// CHECK-DAG: %[[LO:.*]] = ap.constant -128
// CHECK-DAG: %[[HI:.*]] = ap.constant 127
// CHECK: ap.constrain %{{.*}}, [%[[LO]], %[[HI]]] : !ap.int
func.func @bits_to_sint(%a: !ap.bits) -> !ap.int {
  %c8 = arith.constant 8 : index
  %ac = ap.bits.constrain %a, %c8 : !ap.bits
  %v = ap.bits.to_sint %ac : !ap.bits -> !ap.int
  return %v : !ap.int
}

// Bitvector: chained propagation (from_static -> add -> extract).
// CHECK-LABEL: func.func @bits_chain
// CHECK: %[[C16:.*]] = arith.constant 16 : index
// CHECK: ap.bits.extract
// CHECK: ap.bits.constrain %{{.*}}, %[[C16]] : !ap.bits
func.func @bits_chain(%a: i32, %b: i32) -> !ap.bits {
  %x = ap.bits.from_static %a : i32 -> !ap.bits
  %y = ap.bits.from_static %b : i32 -> !ap.bits
  %sum = ap.bits.add %x, %y : !ap.bits
  %c0 = arith.constant 0 : index
  %c16 = arith.constant 16 : index
  %lo = ap.bits.extract %sum, %c0, %c16 : !ap.bits
  return %lo : !ap.bits
}

// No propagation: unconstrained bitvector input.
// CHECK-LABEL: func.func @bits_unconstrained
// CHECK: ap.bits.add
// CHECK-NOT: ap.bits.constrain
func.func @bits_unconstrained(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %sum = ap.bits.add %a, %b : !ap.bits
  return %sum : !ap.bits
}

// Bitvector: inject preserves target width.
// CHECK-LABEL: func.func @bits_inject
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.inject
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_inject(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %c8 = arith.constant 8 : index
  %c0 = arith.constant 0 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %bc = ap.bits.constrain %b, %c8 : !ap.bits
  %inj = ap.bits.inject %ac, %c0, %bc : !ap.bits
  return %inj : !ap.bits
}

// Binary op: only RHS constrained -> still propagates (same-width invariant).
// CHECK-LABEL: func.func @bits_partial_rhs
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.add
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_partial_rhs(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %bc = ap.bits.constrain %b, %c32 : !ap.bits
  %sum = ap.bits.add %a, %bc : !ap.bits
  return %sum : !ap.bits
}

// Already-constrained result: skip propagation.
// CHECK-LABEL: func.func @bits_already_constrained
// CHECK: ap.bits.add
// CHECK: ap.bits.constrain
// CHECK-NOT: ap.bits.constrain
func.func @bits_already_constrained(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %bc = ap.bits.constrain %b, %c32 : !ap.bits
  %sum = ap.bits.add %ac, %bc : !ap.bits
  %sum_w = ap.bits.constrain %sum, %c32 : !ap.bits
  return %sum_w : !ap.bits
}

// Concat: not all inputs constrained -> no propagation.
// CHECK-LABEL: func.func @bits_concat_partial
// CHECK: ap.bits.concat
// CHECK-NOT: ap.bits.constrain
func.func @bits_concat_partial(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %c16 = arith.constant 16 : index
  %ac = ap.bits.constrain %a, %c16 : !ap.bits
  %cat = ap.bits.concat %ac, %b : !ap.bits
  return %cat : !ap.bits
}

// Concat: three inputs.
// CHECK-LABEL: func.func @bits_concat3
// CHECK: %[[C24:.*]] = arith.constant 24 : index
// CHECK: ap.bits.concat
// CHECK: ap.bits.constrain %{{.*}}, %[[C24]] : !ap.bits
func.func @bits_concat3(%a: !ap.bits, %b: !ap.bits, %c: !ap.bits) -> !ap.bits {
  %c8 = arith.constant 8 : index
  %ac = ap.bits.constrain %a, %c8 : !ap.bits
  %bc = ap.bits.constrain %b, %c8 : !ap.bits
  %cc = ap.bits.constrain %c, %c8 : !ap.bits
  %cat = ap.bits.concat %ac, %bc, %cc : !ap.bits
  return %cat : !ap.bits
}

// Bitvector: reverse preserves width.
// CHECK-LABEL: func.func @bits_reverse
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.reverse
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_reverse(%a: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %rev = ap.bits.reverse %ac : !ap.bits
  return %rev : !ap.bits
}

// Bitvector: sext width is the target operand.
// CHECK-LABEL: func.func @bits_sext
// CHECK: %[[C64:.*]] = arith.constant 64 : index
// CHECK: ap.bits.sext
// CHECK: ap.bits.constrain %{{.*}}, %[[C64]] : !ap.bits
func.func @bits_sext(%a: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %c64 = arith.constant 64 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %ext = ap.bits.sext %ac, %c64 : !ap.bits
  return %ext : !ap.bits
}

// Bitvector: trunc width is the target operand.
// CHECK-LABEL: func.func @bits_trunc
// CHECK: %[[C16:.*]] = arith.constant 16 : index
// CHECK: ap.bits.trunc
// CHECK: ap.bits.constrain %{{.*}}, %[[C16]] : !ap.bits
func.func @bits_trunc(%a: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %c16 = arith.constant 16 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %t = ap.bits.trunc %ac, %c16 : !ap.bits
  return %t : !ap.bits
}

// Bitvector: ones width is the width operand.
// CHECK-LABEL: func.func @bits_ones
// CHECK: %[[C8:.*]] = arith.constant 8 : index
// CHECK: ap.bits.ones
// CHECK: ap.bits.constrain %{{.*}}, %[[C8]] : !ap.bits
func.func @bits_ones() -> !ap.bits {
  %c8 = arith.constant 8 : index
  %bv = ap.bits.ones %c8 : !ap.bits
  return %bv : !ap.bits
}

// Bitvector: xor preserves width.
// CHECK-LABEL: func.func @bits_xor
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.xor
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_xor(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %bc = ap.bits.constrain %b, %c32 : !ap.bits
  %x = ap.bits.xor %ac, %bc : !ap.bits
  return %x : !ap.bits
}

// to_uint: unconstrained input -> no range constraint.
// CHECK-LABEL: func.func @bits_to_uint_unconstrained
// CHECK: ap.bits.to_uint
// CHECK-NOT: ap.constrain
func.func @bits_to_uint_unconstrained(%a: !ap.bits) -> !ap.int {
  %v = ap.bits.to_uint %a : !ap.bits -> !ap.int
  return %v : !ap.int
}

// Non-constant width: propagation still occurs with SSA value.
// CHECK-LABEL: func.func @bits_nonconstant_width
// CHECK: ap.bits.not
// CHECK: ap.bits.constrain
func.func @bits_nonconstant_width(%a: !ap.bits, %w: index) -> !ap.bits {
  %ac = ap.bits.constrain %a, %w : !ap.bits
  %neg = ap.bits.not %ac : !ap.bits
  return %neg : !ap.bits
}

// Arbitrary bitvector: width is the width operand.
// CHECK-LABEL: func.func @bits_arbitrary
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.arbitrary
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_arbitrary() -> !ap.bits {
  %c32 = arith.constant 32 : index
  %bv = ap.bits.arbitrary %c32 : !ap.bits
  return %bv : !ap.bits
}

// lshr preserves bv width.
// CHECK-LABEL: func.func @bits_lshr
// CHECK: %[[C32:.*]] = arith.constant 32 : index
// CHECK: ap.bits.lshr
// CHECK: ap.bits.constrain %{{.*}}, %[[C32]] : !ap.bits
func.func @bits_lshr(%a: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %c4 = arith.constant 4 : index
  %ac = ap.bits.constrain %a, %c32 : !ap.bits
  %shifted = ap.bits.lshr %ac, %c4 : !ap.bits
  return %shifted : !ap.bits
}
