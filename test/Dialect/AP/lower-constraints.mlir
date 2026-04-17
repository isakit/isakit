// RUN: %sl-opt --ap-lower-constraints %s | FileCheck %s

// Bits constrain on function argument: type becomes !ap.bits<32>.
// CHECK-LABEL: func.func @bits_arg
// CHECK-SAME: (%arg0: !ap.bits<32>) -> !ap.bits<32>
// CHECK-NOT: ap.bits.constrain
// CHECK: return %arg0 : !ap.bits<32>
func.func @bits_arg(%a: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %a_w = ap.bits.constrain %a, %c32 : !ap.bits
  return %a_w : !ap.bits
}

// Two bits arguments with same width.
// CHECK-LABEL: func.func @bits_two_args
// CHECK-SAME: (%arg0: !ap.bits<32>, %arg1: !ap.bits<32>) -> !ap.bits<32>
// CHECK-NOT: ap.bits.constrain
// CHECK: ap.bits.add %arg0, %arg1 : !ap.bits<32>
func.func @bits_two_args(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %a_w = ap.bits.constrain %a, %c32 : !ap.bits
  %b_w = ap.bits.constrain %b, %c32 : !ap.bits
  %sum = ap.bits.add %a_w, %b_w : !ap.bits
  return %sum : !ap.bits
}

// Integer constrain with exact values: type becomes !ap.int<4, 8>.
// CHECK-LABEL: func.func @int_exact
// CHECK-SAME: (%arg0: !ap.int<4, 8>) -> !ap.int<4, 8>
// CHECK-NOT: ap.constrain
// CHECK: return %arg0 : !ap.int<4, 8>
func.func @int_exact(%n: !ap.int) -> !ap.int {
  %c4 = ap.constant 4 : !ap.int
  %c8 = ap.constant 8 : !ap.int
  %nc = ap.constrain %n, {%c4, %c8} : !ap.int
  return %nc : !ap.int
}

// Integer constrain with range: type becomes !ap.int<[0, 255]>.
// CHECK-LABEL: func.func @int_range
// CHECK-SAME: (%arg0: !ap.int<[0, 255]>) -> !ap.int<[0, 255]>
// CHECK-NOT: ap.constrain
// CHECK: return %arg0 : !ap.int<[0, 255]>
func.func @int_range(%n: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %nc = ap.constrain %n, [%c0, %c255] : !ap.int
  return %nc : !ap.int
}

// SameOperandsAndResultType forward propagation.
// CHECK-LABEL: func.func @propagate_binary
// CHECK: ap.addi %arg0, %arg1 : (!ap.int<[0, 255]>, !ap.int<[0, 255]>) -> !ap.int
func.func @propagate_binary(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %sum = ap.addi %ac, %bc : (!ap.int, !ap.int) -> !ap.int
  return %sum : !ap.int
}

// Dynamic constraint: erased but type stays unconstrained.
// CHECK-LABEL: func.func @dynamic_bits
// CHECK-NOT: ap.bits.constrain
// CHECK: return %arg0 : !ap.bits
func.func @dynamic_bits(%a: !ap.bits, %w: index) -> !ap.bits {
  %a_w = ap.bits.constrain %a, %w : !ap.bits
  return %a_w : !ap.bits
}

// Dynamic integer constraint: erased but type stays unconstrained.
// CHECK-LABEL: func.func @dynamic_int
// CHECK-NOT: ap.constrain
// CHECK: return %arg0 : !ap.int
func.func @dynamic_int(%n: !ap.int, %lo: !ap.int, %hi: !ap.int) -> !ap.int {
  %nc = ap.constrain %n, [%lo, %hi] : !ap.int
  return %nc : !ap.int
}

// Call site update: caller gets updated result type.
// CHECK-LABEL: func.func @callee
// CHECK-SAME: (%arg0: !ap.bits<16>) -> !ap.bits<16>
// CHECK-LABEL: func.func @caller
// CHECK: call @callee(%arg0) : (!ap.bits<16>) -> !ap.bits<16>
func.func @callee(%a: !ap.bits) -> !ap.bits {
  %c16 = arith.constant 16 : index
  %a_w = ap.bits.constrain %a, %c16 : !ap.bits
  return %a_w : !ap.bits
}

func.func @caller(%x: !ap.bits) -> !ap.bits {
  %c16 = arith.constant 16 : index
  %x_w = ap.bits.constrain %x, %c16 : !ap.bits
  %r = func.call @callee(%x_w) : (!ap.bits) -> !ap.bits
  return %r : !ap.bits
}

// Single exact value.
// CHECK-LABEL: func.func @int_single
// CHECK-SAME: (%arg0: !ap.int<42>)
// CHECK-NOT: ap.constrain
func.func @int_single(%n: !ap.int) -> !ap.int {
  %c42 = ap.constant 42 : !ap.int
  %nc = ap.constrain %n, {%c42} : !ap.int
  return %nc : !ap.int
}

// Negative range.
// CHECK-LABEL: func.func @int_neg_range
// CHECK-SAME: (%arg0: !ap.int<[-128, 127]>)
func.func @int_neg_range(%n: !ap.int) -> !ap.int {
  %clo = ap.constant -128 : !ap.int
  %chi = ap.constant 127 : !ap.int
  %nc = ap.constrain %n, [%clo, %chi] : !ap.int
  return %nc : !ap.int
}
