// RUN: %sl-opt --ap-to-smt %s | FileCheck %s

// Constrained integer addition lowers to BV add.
// CHECK-LABEL: func.func @constrained_add
// CHECK-SAME: (%[[A:.*]]: !smt.bv<9>, %[[B:.*]]: !smt.bv<9>) -> !smt.bv<9>
// CHECK: %[[R:.*]] = smt.bv.add %[[A]], %[[B]] : !smt.bv<9>
// CHECK: return %[[R]]
func.func @constrained_add(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %sum = ap.addi %ac, %bc : !ap.int
  return %sum : !ap.int
}

// Constrained subtraction lowers to BV neg + add.
// CHECK-LABEL: func.func @constrained_sub
// CHECK: smt.bv.neg
// CHECK: smt.bv.add
func.func @constrained_sub(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %r = ap.subi %ac, %bc : !ap.int
  return %r : !ap.int
}

// Constrained comparison lowers to BV cmp / eq / distinct.
// CHECK-LABEL: func.func @constrained_cmp
// CHECK: smt.bv.cmp slt
// CHECK: smt.eq
// CHECK: smt.distinct
func.func @constrained_cmp(%a: !ap.int, %b: !ap.int) -> (i1, i1, i1) {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %lt = ap.cmpi lt, %ac, %bc : !ap.int
  %eq = ap.cmpi eq, %ac, %bc : !ap.int
  %ne = ap.cmpi ne, %ac, %bc : !ap.int
  return %lt, %eq, %ne : i1, i1, i1
}

// Constrained arbitrary lowers to declare_fun.
// CHECK-LABEL: func.func @constrained_arbitrary
// CHECK: smt.declare_fun : !smt.bv<9>
func.func @constrained_arbitrary() -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %x = ap.arbitrary : !ap.int
  %xc = ap.constrain %x, [%c0, %c255] : !ap.int
  return %xc : !ap.int
}

// Constrained BV constant.
// CHECK-LABEL: func.func @constrained_constant
// CHECK: smt.bv.constant #smt.bv<42> : !smt.bv<9>
func.func @constrained_constant() -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %c42 = ap.constant 42 : !ap.int
  %r = ap.constrain %c42, [%c0, %c255] : !ap.int
  return %r : !ap.int
}

// Constrained multiplication and division.
// CHECK-LABEL: func.func @constrained_mul_div
// CHECK: smt.bv.mul
// CHECK: smt.bv.sdiv
// CHECK: smt.bv.srem
// CHECK: smt.bv.smod
func.func @constrained_mul_div(%a: !ap.int, %b: !ap.int) -> (!ap.int, !ap.int, !ap.int, !ap.int) {
  %c0 = ap.constant 0 : !ap.int
  %c127 = ap.constant 127 : !ap.int
  %ac = ap.constrain %a, [%c0, %c127] : !ap.int
  %bc = ap.constrain %b, [%c0, %c127] : !ap.int
  %m = ap.muli %ac, %bc : !ap.int
  %mc = ap.constrain %m, [%c0, %c127] : !ap.int
  %d = ap.divi %ac, %bc : !ap.int
  %dc = ap.constrain %d, [%c0, %c127] : !ap.int
  %r = ap.remi %ac, %bc : !ap.int
  %rc = ap.constrain %r, [%c0, %c127] : !ap.int
  %mo = ap.modi %ac, %bc : !ap.int
  %moc = ap.constrain %mo, [%c0, %c127] : !ap.int
  return %mc, %dc, %rc, %moc : !ap.int, !ap.int, !ap.int, !ap.int
}

// Constrained shifts.
// CHECK-LABEL: func.func @constrained_shifts
// CHECK: smt.bv.shl
// CHECK: smt.bv.ashr
func.func @constrained_shifts(%a: !ap.int, %b: !ap.int) -> (!ap.int, !ap.int) {
  %c0 = ap.constant 0 : !ap.int
  %c127 = ap.constant 127 : !ap.int
  %ac = ap.constrain %a, [%c0, %c127] : !ap.int
  %bc = ap.constrain %b, [%c0, %c127] : !ap.int
  %sl = ap.shli %ac, %bc : !ap.int
  %slc = ap.constrain %sl, [%c0, %c127] : !ap.int
  %sr = ap.shri %ac, %bc : !ap.int
  %src = ap.constrain %sr, [%c0, %c127] : !ap.int
  return %slc, %src : !ap.int, !ap.int
}

// Constrained negi and absi.
// CHECK-LABEL: func.func @constrained_unary
// CHECK: smt.bv.neg
// CHECK: smt.bv.cmp slt
// CHECK: smt.ite
func.func @constrained_unary(%a: !ap.int) -> (!ap.int, !ap.int) {
  %cn128 = ap.constant -128 : !ap.int
  %c127 = ap.constant 127 : !ap.int
  %ac = ap.constrain %a, [%cn128, %c127] : !ap.int
  %n = ap.negi %ac : !ap.int
  %nc = ap.constrain %n, [%cn128, %c127] : !ap.int
  %ab = ap.absi %ac : !ap.int
  %abc = ap.constrain %ab, [%cn128, %c127] : !ap.int
  return %nc, %abc : !ap.int, !ap.int
}

// Unconstrained integer addition lowers to SMT int.
// CHECK-LABEL: func.func @unconstrained_add
// CHECK-SAME: (%[[A:.*]]: !smt.int, %[[B:.*]]: !smt.int) -> !smt.int
// CHECK: %[[R:.*]] = smt.int.add %[[A]], %[[B]]
// CHECK: return %[[R]]
func.func @unconstrained_add(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %sum = ap.addi %a, %b : !ap.int
  return %sum : !ap.int
}

// Unconstrained subtraction.
// CHECK-LABEL: func.func @unconstrained_sub
// CHECK: smt.int.sub
func.func @unconstrained_sub(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %r = ap.subi %a, %b : !ap.int
  return %r : !ap.int
}

// Unconstrained multiplication.
// CHECK-LABEL: func.func @unconstrained_mul
// CHECK: smt.int.mul
func.func @unconstrained_mul(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %r = ap.muli %a, %b : !ap.int
  return %r : !ap.int
}

// Unconstrained modi maps directly.
// CHECK-LABEL: func.func @unconstrained_mod
// CHECK: smt.int.mod
func.func @unconstrained_mod(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %r = ap.modi %a, %b : !ap.int
  return %r : !ap.int
}

// Unconstrained absi maps to smt.int.abs.
// CHECK-LABEL: func.func @unconstrained_abs
// CHECK: smt.int.abs
func.func @unconstrained_abs(%a: !ap.int) -> !ap.int {
  %r = ap.absi %a : !ap.int
  return %r : !ap.int
}

// Unconstrained negi lowers to smt.int.sub 0.
// CHECK-LABEL: func.func @unconstrained_neg
// CHECK: smt.int.constant 0
// CHECK: smt.int.sub
func.func @unconstrained_neg(%a: !ap.int) -> !ap.int {
  %r = ap.negi %a : !ap.int
  return %r : !ap.int
}

// Unconstrained comparison.
// CHECK-LABEL: func.func @unconstrained_cmp
// CHECK: smt.int.cmp lt
// CHECK: smt.eq
// CHECK: smt.distinct
func.func @unconstrained_cmp(%a: !ap.int, %b: !ap.int) -> (i1, i1, i1) {
  %lt = ap.cmpi lt, %a, %b : !ap.int
  %eq = ap.cmpi eq, %a, %b : !ap.int
  %ne = ap.cmpi ne, %a, %b : !ap.int
  return %lt, %eq, %ne : i1, i1, i1
}

// Unconstrained constant.
// CHECK-LABEL: func.func @unconstrained_constant
// CHECK: smt.int.constant 42
func.func @unconstrained_constant() -> !ap.int {
  %c42 = ap.constant 42 : !ap.int
  return %c42 : !ap.int
}

// Unconstrained arbitrary lowers to declare_fun.
// CHECK-LABEL: func.func @unconstrained_arbitrary
// CHECK: smt.declare_fun : !smt.int
func.func @unconstrained_arbitrary() -> !ap.int {
  %x = ap.arbitrary : !ap.int
  return %x : !ap.int
}

// Unconstrained mini/maxi lower to ite+cmp.
// CHECK-LABEL: func.func @unconstrained_minmax
// CHECK: smt.int.cmp le
// CHECK: smt.ite
// CHECK: smt.int.cmp ge
// CHECK: smt.ite
func.func @unconstrained_minmax(%a: !ap.int, %b: !ap.int) -> (!ap.int, !ap.int) {
  %mn = ap.mini %a, %b : !ap.int
  %mx = ap.maxi %a, %b : !ap.int
  return %mn, %mx : !ap.int, !ap.int
}

// Unconstrained truncating division synthesized from abs + div + ite.
// CHECK-LABEL: func.func @unconstrained_divi
// CHECK: smt.int.abs
// CHECK: smt.int.abs
// CHECK: smt.int.div
// CHECK: smt.int.sub
// CHECK: smt.int.cmp lt
// CHECK: smt.int.cmp lt
// CHECK: smt.xor
// CHECK: smt.ite
func.func @unconstrained_divi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %r = ap.divi %a, %b : !ap.int
  return %r : !ap.int
}

// Unconstrained remainder synthesized from abs + mod + ite.
// CHECK-LABEL: func.func @unconstrained_remi
// CHECK: smt.int.abs
// CHECK: smt.int.abs
// CHECK: smt.int.mod
// CHECK: smt.int.sub
// CHECK: smt.int.cmp lt
// CHECK: smt.ite
func.func @unconstrained_remi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %r = ap.remi %a, %b : !ap.int
  return %r : !ap.int
}

// Unconstrained floor division: uses smt.int.div + ite for negative divisor.
// CHECK-LABEL: func.func @unconstrained_floordivi
// CHECK: smt.int.div
// CHECK: smt.int.sub
// CHECK: smt.int.div
// CHECK: smt.int.mod
// CHECK: smt.distinct
// CHECK: smt.int.add
// CHECK: smt.ite
// CHECK: smt.int.sub
// CHECK: smt.int.cmp gt
// CHECK: smt.ite
func.func @unconstrained_floordivi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %r = ap.floordivi %a, %b : !ap.int
  return %r : !ap.int
}

// Unconstrained ceiling division.
// CHECK-LABEL: func.func @unconstrained_ceildivi
// CHECK: smt.int.div
// CHECK: smt.int.mod
// CHECK: smt.distinct
// CHECK: smt.int.add
// CHECK: smt.ite
// CHECK: smt.int.div
// CHECK: smt.int.sub
// CHECK: smt.int.cmp gt
// CHECK: smt.ite
func.func @unconstrained_ceildivi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %r = ap.ceildivi %a, %b : !ap.int
  return %r : !ap.int
}

// Constrained BV floordivi synthesis.
// CHECK-LABEL: func.func @constrained_floordivi
// CHECK: smt.bv.sdiv
// CHECK: smt.bv.srem
// CHECK: smt.distinct
// CHECK: smt.bv.cmp slt
// CHECK: smt.bv.cmp slt
// CHECK: smt.xor
// CHECK: smt.and
// CHECK: smt.bv.neg
// CHECK: smt.bv.add
// CHECK: smt.ite
func.func @constrained_floordivi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %cn128 = ap.constant -128 : !ap.int
  %c127 = ap.constant 127 : !ap.int
  %ac = ap.constrain %a, [%cn128, %c127] : !ap.int
  %bc = ap.constrain %b, [%cn128, %c127] : !ap.int
  %r = ap.floordivi %ac, %bc : !ap.int
  %rc = ap.constrain %r, [%cn128, %c127] : !ap.int
  return %rc : !ap.int
}

// Constrained BV ceildivi synthesis.
// CHECK-LABEL: func.func @constrained_ceildivi
// CHECK: smt.bv.sdiv
// CHECK: smt.bv.srem
// CHECK: smt.distinct
// CHECK: smt.bv.cmp slt
// CHECK: smt.bv.cmp slt
// CHECK: smt.eq
// CHECK: smt.and
// CHECK: smt.bv.add
// CHECK: smt.ite
func.func @constrained_ceildivi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %cn128 = ap.constant -128 : !ap.int
  %c127 = ap.constant 127 : !ap.int
  %ac = ap.constrain %a, [%cn128, %c127] : !ap.int
  %bc = ap.constrain %b, [%cn128, %c127] : !ap.int
  %r = ap.ceildivi %ac, %bc : !ap.int
  %rc = ap.constrain %r, [%cn128, %c127] : !ap.int
  return %rc : !ap.int
}

// Constrained BV mini/maxi synthesis.
// CHECK-LABEL: func.func @constrained_minmax
// CHECK: smt.bv.cmp sle
// CHECK: smt.ite
// CHECK: smt.bv.cmp sge
// CHECK: smt.ite
func.func @constrained_minmax(%a: !ap.int, %b: !ap.int) -> (!ap.int, !ap.int) {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %mn = ap.mini %ac, %bc : !ap.int
  %mx = ap.maxi %ac, %bc : !ap.int
  return %mn, %mx : !ap.int, !ap.int
}

// Result not constrained but operands are: should infer BV from operands.
// CHECK-LABEL: func.func @inferred_bv_from_operands
// CHECK-SAME: (%[[A:.*]]: !smt.bv<9>, %[[B:.*]]: !smt.bv<9>) -> !smt.bv<9>
// CHECK: smt.bv.add %[[A]], %[[B]] : !smt.bv<9>
// CHECK-NOT: smt.int
func.func @inferred_bv_from_operands(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  // Result has no constrain, but operands are BV -- should stay BV.
  %sum = ap.addi %ac, %bc : !ap.int
  return %sum : !ap.int
}

// Chain of ops without constrains on intermediates.
// CHECK-LABEL: func.func @bv_chain
// CHECK-SAME: (%[[A:.*]]: !smt.bv<9>, %[[B:.*]]: !smt.bv<9>) -> !smt.bv<9>
// CHECK: %[[S:.*]] = smt.bv.add
// CHECK: smt.bv.mul %[[S]]
// CHECK-NOT: smt.int
func.func @bv_chain(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %sum = ap.addi %ac, %bc : !ap.int
  %prod = ap.muli %sum, %ac : !ap.int
  return %prod : !ap.int
}

// Mixed constrained/unconstrained operands: should use Int mode
// and convert BV operand via bv2int.
// CHECK-LABEL: func.func @mixed_bv_int
// CHECK-SAME: (%[[A:.*]]: !smt.bv<9>, %[[B:.*]]: !smt.int) -> !smt.int
// CHECK: smt.bv2int %[[A]] signed
// CHECK: smt.int.add
func.func @mixed_bv_int(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  // b is unconstrained, a is constrained -- mixed.
  %sum = ap.addi %ac, %b : !ap.int
  return %sum : !ap.int
}

// Mixed comparison: BV operand vs Int operand uses Int mode.
// CHECK-LABEL: func.func @mixed_cmp
// CHECK: smt.bv2int
// CHECK: smt.int.cmp lt
func.func @mixed_cmp(%a: !ap.int, %b: !ap.int) -> i1 {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %r = ap.cmpi lt, %ac, %b : !ap.int
  return %r : i1
}

// Negative constant in BV mode.
// CHECK-LABEL: func.func @negative_bv_constant
// CHECK: smt.bv.constant #smt.bv<-10> : !smt.bv<8>
func.func @negative_bv_constant() -> !ap.int {
  %cn128 = ap.constant -128 : !ap.int
  %c127 = ap.constant 127 : !ap.int
  %cn10 = ap.constant -10 : !ap.int
  %r = ap.constrain %cn10, [%cn128, %c127] : !ap.int
  return %r : !ap.int
}

// Different constrain widths on two operands: result uses max width.
// CHECK-LABEL: func.func @different_widths
// CHECK-SAME: (%[[A:.*]]: !smt.bv<9>, %[[B:.*]]: !smt.bv<4>)
// CHECK: smt.bv.extract
// CHECK-SAME: -> !smt.bv<1>
// CHECK: smt.bv.repeat
// CHECK: smt.bv.concat
// CHECK: smt.bv.add
// CHECK-SAME: !smt.bv<9>
func.func @different_widths(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %c7 = ap.constant 7 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c7] : !ap.int
  %sum = ap.addi %ac, %bc : !ap.int
  return %sum : !ap.int
}

// Exact value constraint: integer{4, 8} needs 5 bits.
// CHECK-LABEL: func.func @exact_value_constraint
// CHECK-SAME: (%[[A:.*]]: !smt.bv<5>)
func.func @exact_value_constraint(%a: !ap.int) -> !ap.int {
  %c4 = ap.constant 4 : !ap.int
  %c8 = ap.constant 8 : !ap.int
  %ac = ap.constrain %a, {%c4, %c8} : !ap.int
  return %ac : !ap.int
}

// Unconstrained negative constant.
// CHECK-LABEL: func.func @unconstrained_negative_constant
// CHECK: smt.int.constant -42
func.func @unconstrained_negative_constant() -> !ap.int {
  %cn42 = ap.constant -42 : !ap.int
  return %cn42 : !ap.int
}

// All comparison predicates in unconstrained mode.
// CHECK-LABEL: func.func @unconstrained_all_cmp
// CHECK: smt.int.cmp le
// CHECK: smt.int.cmp gt
// CHECK: smt.int.cmp ge
func.func @unconstrained_all_cmp(%a: !ap.int, %b: !ap.int) -> (i1, i1, i1) {
  %le = ap.cmpi le, %a, %b : !ap.int
  %gt = ap.cmpi gt, %a, %b : !ap.int
  %ge = ap.cmpi ge, %a, %b : !ap.int
  return %le, %gt, %ge : i1, i1, i1
}

// All comparison predicates in constrained BV mode.
// CHECK-LABEL: func.func @constrained_all_cmp
// CHECK: smt.bv.cmp sle
// CHECK: smt.bv.cmp sgt
// CHECK: smt.bv.cmp sge
func.func @constrained_all_cmp(%a: !ap.int, %b: !ap.int) -> (i1, i1, i1) {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %le = ap.cmpi le, %ac, %bc : !ap.int
  %gt = ap.cmpi gt, %ac, %bc : !ap.int
  %ge = ap.cmpi ge, %ac, %bc : !ap.int
  return %le, %gt, %ge : i1, i1, i1
}

// Function with no AP ops: pass is a no-op.
// CHECK-LABEL: func.func @no_ap_ops
// CHECK-SAME: (%[[A:.*]]: i32) -> i32
// CHECK: return %[[A]]
func.func @no_ap_ops(%a: i32) -> i32 {
  return %a : i32
}

// Non-AP users of an arg prevent conversion.
func.func private @external_sink(!ap.int)
// CHECK-LABEL: func.func @non_ap_user
// CHECK-SAME: (%[[A:.*]]: !ap.int)
func.func @non_ap_user(%a: !ap.int) {
  func.call @external_sink(%a) : (!ap.int) -> ()
  return
}

// Unconvertible arg propagates: if %a has a non-AP user and shares an
// ap.addi with %b, neither arg is converted (prevents mixed types).
// CHECK-LABEL: func.func @unconvertible_propagates
// CHECK-SAME: (%[[A:.*]]: !ap.int, %[[B:.*]]: !ap.int) -> !ap.int
// CHECK: ap.addi %[[A]], %[[B]] : !ap.int
func.func @unconvertible_propagates(%a: !ap.int, %b: !ap.int) -> !ap.int {
  func.call @external_sink(%a) : (!ap.int) -> ()
  %sum = ap.addi %a, %b : !ap.int
  return %sum : !ap.int
}

// Constant sharing an op with an unconvertible arg stays as ap.constant.
// CHECK-LABEL: func.func @unconvertible_constant
// CHECK-SAME: (%[[A:.*]]: !ap.int) -> !ap.int
// CHECK: ap.constant 1
// CHECK: ap.addi %[[A]]
func.func @unconvertible_constant(%a: !ap.int) -> !ap.int {
  func.call @external_sink(%a) : (!ap.int) -> ()
  %c1 = ap.constant 1 : !ap.int
  %sum = ap.addi %a, %c1 : !ap.int
  return %sum : !ap.int
}

// extsi: signed extension into constrained BV (8 -> 12 bits, multi-bit extend).
// CHECK-LABEL: func.func @bv_extsi
// CHECK: builtin.unrealized_conversion_cast %{{.*}} : i8 to !smt.bv<8>
// CHECK: smt.bv.extract
// CHECK: smt.bv.repeat
// CHECK: smt.bv.concat
func.func @bv_extsi(%x: i8) -> !ap.int {
  %e = ap.extsi %x : i8 -> !ap.int
  %c0 = ap.constant 0 : !ap.int
  %c2047 = ap.constant 2047 : !ap.int
  %ec = ap.constrain %e, [%c0, %c2047] : !ap.int
  return %ec : !ap.int
}

// extui: unsigned extension into constrained BV uses zero-fill concat.
// CHECK-LABEL: func.func @bv_extui
// CHECK: builtin.unrealized_conversion_cast %{{.*}} : i8 to !smt.bv<8>
// CHECK: smt.bv.constant #smt.bv<0> : !smt.bv<1>
// CHECK: smt.bv.concat
func.func @bv_extui(%x: i8) -> !ap.int {
  %e = ap.extui %x : i8 -> !ap.int
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ec = ap.constrain %e, [%c0, %c255] : !ap.int
  return %ec : !ap.int
}

// trunci: constrained BV to fixed-width uses extract + cast back.
// CHECK-LABEL: func.func @bv_trunci
// CHECK: smt.bv.extract {{.*}} : (!smt.bv<9>) -> !smt.bv<4>
// CHECK: builtin.unrealized_conversion_cast {{.*}} : !smt.bv<4> to i4
func.func @bv_trunci(%a: !ap.int) -> i4 {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %t = ap.trunci %ac : !ap.int -> i4
  return %t : i4
}

// extsi in Int mode: uses bv2int signed.
// CHECK-LABEL: func.func @int_extsi
// CHECK: builtin.unrealized_conversion_cast %{{.*}} : i8 to !smt.bv<8>
// CHECK: smt.bv2int {{.*}} signed
func.func @int_extsi(%x: i8) -> !ap.int {
  %e = ap.extsi %x : i8 -> !ap.int
  return %e : !ap.int
}

// extui in Int mode: uses bv2int unsigned (no 'signed' attr).
// CHECK-LABEL: func.func @int_extui
// CHECK: builtin.unrealized_conversion_cast %{{.*}} : i8 to !smt.bv<8>
// CHECK: smt.bv2int
// CHECK-NOT: signed
func.func @int_extui(%x: i8) -> !ap.int {
  %e = ap.extui %x : i8 -> !ap.int
  return %e : !ap.int
}

// Width-1 sign extension: extBits==1 path in castBVToWidth.
// Narrower operand (bv<4>) sign-extended to bv<5> with a single-bit concat.
// CHECK-LABEL: func.func @single_bit_sign_extend
// CHECK-SAME: (%[[A:.*]]: !smt.bv<5>, %[[B:.*]]: !smt.bv<4>)
// CHECK: smt.bv.extract %[[B]] from 3 : (!smt.bv<4>) -> !smt.bv<1>
// CHECK-NOT: smt.bv.repeat
// CHECK: smt.bv.concat {{.*}} : !smt.bv<1>, !smt.bv<4>
// CHECK: smt.bv.add
func.func @single_bit_sign_extend(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c15 = ap.constant 15 : !ap.int
  %c7 = ap.constant 7 : !ap.int
  %ac = ap.constrain %a, [%c0, %c15] : !ap.int
  %bc = ap.constrain %b, [%c0, %c7] : !ap.int
  %sum = ap.addi %ac, %bc : !ap.int
  return %sum : !ap.int
}
