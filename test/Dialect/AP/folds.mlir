// RUN: %sl-opt %s --canonicalize | FileCheck %s

// CHECK-LABEL: func.func @fold_addi
func.func @fold_addi() -> !ap.int {
  %a = ap.constant 10 : !ap.int
  %b = ap.constant 20 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 30 : !ap.int
  %c = ap.addi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_addi_negative
func.func @fold_addi_negative() -> !ap.int {
  %a = ap.constant 10 : !ap.int
  %b = ap.constant -3 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 7 : !ap.int
  %c = ap.addi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_subi
func.func @fold_subi() -> !ap.int {
  %a = ap.constant 10 : !ap.int
  %b = ap.constant 20 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -10 : !ap.int
  %c = ap.subi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_muli
func.func @fold_muli() -> !ap.int {
  %a = ap.constant 999999999 : !ap.int
  %b = ap.constant 999999999 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 999999998000000001 : !ap.int
  %c = ap.muli %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_divi
func.func @fold_divi() -> !ap.int {
  %a = ap.constant -7 : !ap.int
  %b = ap.constant 2 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -3 : !ap.int
  %c = ap.divi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_floordivi
func.func @fold_floordivi() -> !ap.int {
  %a = ap.constant -7 : !ap.int
  %b = ap.constant 2 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -4 : !ap.int
  %c = ap.floordivi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_ceildivi
func.func @fold_ceildivi() -> !ap.int {
  %a = ap.constant -7 : !ap.int
  %b = ap.constant 2 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -3 : !ap.int
  %c = ap.ceildivi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_remi
func.func @fold_remi() -> !ap.int {
  %a = ap.constant -7 : !ap.int
  %b = ap.constant 3 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -1 : !ap.int
  %c = ap.remi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_modi
func.func @fold_modi() -> !ap.int {
  %a = ap.constant -7 : !ap.int
  %b = ap.constant 3 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 2 : !ap.int
  %c = ap.modi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_remi_neg_divisor
// remi sign follows dividend: remi(7, -3) = 1.
func.func @fold_remi_neg_divisor() -> !ap.int {
  %a = ap.constant 7 : !ap.int
  %b = ap.constant -3 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 1 : !ap.int
  %c = ap.remi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_modi_neg_divisor
// modi pairs with floordiv: modi(7, -3) = -2.
func.func @fold_modi_neg_divisor() -> !ap.int {
  %a = ap.constant 7 : !ap.int
  %b = ap.constant -3 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -2 : !ap.int
  %c = ap.modi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_powi
func.func @fold_powi() -> !ap.int {
  %a = ap.constant 2 : !ap.int
  %b = ap.constant 10 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 1024 : !ap.int
  %c = ap.powi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_shli
func.func @fold_shli() -> !ap.int {
  %a = ap.constant 1 : !ap.int
  %b = ap.constant 32 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 4294967296 : !ap.int
  %c = ap.shli %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_shri
func.func @fold_shri() -> !ap.int {
  %a = ap.constant -100 : !ap.int
  %b = ap.constant 3 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -13 : !ap.int
  %c = ap.shri %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_mini
func.func @fold_mini() -> !ap.int {
  %a = ap.constant 10 : !ap.int
  %b = ap.constant -5 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -5 : !ap.int
  %c = ap.mini %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_maxi
func.func @fold_maxi() -> !ap.int {
  %a = ap.constant 10 : !ap.int
  %b = ap.constant -5 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 10 : !ap.int
  %c = ap.maxi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_negi
func.func @fold_negi() -> !ap.int {
  %a = ap.constant 42 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -42 : !ap.int
  %b = ap.negi %a : !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %b : !ap.int
}

// CHECK-LABEL: func.func @fold_absi
func.func @fold_absi() -> !ap.int {
  %a = ap.constant -42 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 42 : !ap.int
  %b = ap.absi %a : !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %b : !ap.int
}

// CHECK-LABEL: func.func @fold_absi_positive
// Absolute value of a positive is identity.
func.func @fold_absi_positive() -> !ap.int {
  %a = ap.constant 42 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 42 : !ap.int
  %b = ap.absi %a : !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %b : !ap.int
}

// CHECK-LABEL: func.func @fold_chain
// Verify that multi-step constant folding works.
func.func @fold_chain() -> !ap.int {
  %a = ap.constant 10 : !ap.int
  %b = ap.constant 3 : !ap.int
  %c = ap.addi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: %[[C:.+]] = ap.constant 39 : !ap.int
  %d = ap.muli %c, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %d : !ap.int
}

// CHECK-LABEL: func.func @fold_powi_zero_exp
func.func @fold_powi_zero_exp() -> !ap.int {
  %a = ap.constant 42 : !ap.int
  %b = ap.constant 0 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 1 : !ap.int
  %c = ap.powi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_floordivi_exact
// Exact division has the same result for all division modes.
func.func @fold_floordivi_exact() -> !ap.int {
  %a = ap.constant 10 : !ap.int
  %b = ap.constant 5 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 2 : !ap.int
  %c = ap.floordivi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_cmpi_lt
func.func @fold_cmpi_lt() -> i1 {
  %a = ap.constant 10 : !ap.int
  %b = ap.constant 20 : !ap.int
  // CHECK: %[[C:.+]] = arith.constant true
  %c = ap.cmpi lt, %a, %b : !ap.int
  // CHECK: return %[[C]]
  return %c : i1
}

// CHECK-LABEL: func.func @fold_cmpi_eq
func.func @fold_cmpi_eq() -> i1 {
  %a = ap.constant 42 : !ap.int
  %b = ap.constant 42 : !ap.int
  // CHECK: %[[C:.+]] = arith.constant true
  %c = ap.cmpi eq, %a, %b : !ap.int
  // CHECK: return %[[C]]
  return %c : i1
}

// CHECK-LABEL: func.func @fold_cmpi_false
func.func @fold_cmpi_false() -> i1 {
  %a = ap.constant 20 : !ap.int
  %b = ap.constant 10 : !ap.int
  // CHECK: %[[C:.+]] = arith.constant false
  %c = ap.cmpi lt, %a, %b : !ap.int
  // CHECK: return %[[C]]
  return %c : i1
}

// CHECK-LABEL: func.func @fold_cmpi_ne
func.func @fold_cmpi_ne() -> i1 {
  %a = ap.constant 5 : !ap.int
  %b = ap.constant 10 : !ap.int
  // CHECK: %[[C:.+]] = arith.constant true
  %c = ap.cmpi ne, %a, %b : !ap.int
  // CHECK: return %[[C]]
  return %c : i1
}

// CHECK-LABEL: func.func @fold_cmpi_le
func.func @fold_cmpi_le() -> i1 {
  %a = ap.constant 5 : !ap.int
  %b = ap.constant 5 : !ap.int
  // CHECK: %[[C:.+]] = arith.constant true
  %c = ap.cmpi le, %a, %b : !ap.int
  // CHECK: return %[[C]]
  return %c : i1
}

// CHECK-LABEL: func.func @fold_cmpi_gt_false
func.func @fold_cmpi_gt_false() -> i1 {
  %a = ap.constant 5 : !ap.int
  %b = ap.constant 10 : !ap.int
  // CHECK: %[[C:.+]] = arith.constant false
  %c = ap.cmpi gt, %a, %b : !ap.int
  // CHECK: return %[[C]]
  return %c : i1
}

// CHECK-LABEL: func.func @fold_cmpi_ge
func.func @fold_cmpi_ge() -> i1 {
  %a = ap.constant 10 : !ap.int
  %b = ap.constant 5 : !ap.int
  // CHECK: %[[C:.+]] = arith.constant true
  %c = ap.cmpi ge, %a, %b : !ap.int
  // CHECK: return %[[C]]
  return %c : i1
}

// Conversion folds

// CHECK-LABEL: func.func @fold_extsi
func.func @fold_extsi() -> !ap.int {
  %hw = arith.constant 42 : i32
  // CHECK: %[[C:.+]] = ap.constant 42 : !ap.int
  %ap = ap.extsi %hw : i32 -> !ap.int
  // CHECK: return %[[C]]
  return %ap : !ap.int
}

// CHECK-LABEL: func.func @fold_extsi_zero
func.func @fold_extsi_zero() -> !ap.int {
  %hw = arith.constant 0 : i32
  // CHECK: %[[C:.+]] = ap.constant 0 : !ap.int
  %ap = ap.extsi %hw : i32 -> !ap.int
  // CHECK: return %[[C]]
  return %ap : !ap.int
}

// CHECK-LABEL: func.func @fold_extui_zero
func.func @fold_extui_zero() -> !ap.int {
  %hw = arith.constant 0 : i8
  // CHECK: %[[C:.+]] = ap.constant 0 : !ap.int
  %ap = ap.extui %hw : i8 -> !ap.int
  // CHECK: return %[[C]]
  return %ap : !ap.int
}

// CHECK-LABEL: func.func @fold_extsi_negative
func.func @fold_extsi_negative() -> !ap.int {
  %hw = arith.constant -1 : i8
  // CHECK: %[[C:.+]] = ap.constant -1 : !ap.int
  %ap = ap.extsi %hw : i8 -> !ap.int
  // CHECK: return %[[C]]
  return %ap : !ap.int
}

// CHECK-LABEL: func.func @fold_extui
func.func @fold_extui() -> !ap.int {
  %hw = arith.constant -1 : i8
  // CHECK: %[[C:.+]] = ap.constant 255 : !ap.int
  %ap = ap.extui %hw : i8 -> !ap.int
  // CHECK: return %[[C]]
  return %ap : !ap.int
}

// CHECK-LABEL: func.func @fold_trunci
func.func @fold_trunci() -> i16 {
  %a = ap.constant 999 : !ap.int
  // CHECK: %[[C:.+]] = arith.constant 999 : i16
  %t = ap.trunci %a : !ap.int -> i16
  // CHECK: return %[[C]]
  return %t : i16
}

// Constraint folds

// CHECK-LABEL: func.func @fold_constrain
func.func @fold_constrain() -> !ap.int<0 to 255> {
  %a = ap.constant 42 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 42 : !ap.int<0 to 255>
  %c = ap.constrain %a : !ap.int to !ap.int<0 to 255>
  // CHECK: return %[[C]]
  return %c : !ap.int<0 to 255>
}

// CHECK-LABEL: func.func @fold_constrain_exact
// Constrain with exact-value constraint set.
func.func @fold_constrain_exact() -> !ap.int<32, 64> {
  %a = ap.constant 64 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 64 : !ap.int<32, 64>
  %c = ap.constrain %a : !ap.int to !ap.int<32, 64>
  // CHECK: return %[[C]]
  return %c : !ap.int<32, 64>
}

// CHECK-LABEL: func.func @fold_constrain_after_fold
// Constraint violation detected after other folds propagate constants.
func.func @fold_constrain_after_fold() -> !ap.int<0 to 255> {
  %a = ap.constant 200 : !ap.int
  %b = ap.constant 55 : !ap.int
  %c = ap.addi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: %[[C:.+]] = ap.constant 255 : !ap.int<0 to 255>
  %d = ap.constrain %c : !ap.int to !ap.int<0 to 255>
  // CHECK: return %[[C]]
  return %d : !ap.int<0 to 255>
}

// CHECK-LABEL: func.func @fold_relax
func.func @fold_relax() -> !ap.int {
  %a = ap.constant 42 : !ap.int<0 to 255>
  // CHECK: %[[C:.+]] = ap.constant 42 : !ap.int
  %r = ap.relax %a : !ap.int<0 to 255> to !ap.int
  // CHECK: return %[[C]]
  return %r : !ap.int
}

// Real arithmetic folds

// CHECK-LABEL: func.func @fold_addr
func.func @fold_addr() -> !ap.real {
  %a = ap.rconstant 1 / 3 : !ap.real
  %b = ap.rconstant 1 / 6 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 1 / 2 : !ap.real
  %c = ap.addr %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_subr
func.func @fold_subr() -> !ap.real {
  %a = ap.rconstant 1 / 2 : !ap.real
  %b = ap.rconstant 1 / 3 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 1 / 6 : !ap.real
  %c = ap.subr %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_mulr
// GCD reduction: 2/3 * 3/4 = 6/12 = 1/2.
func.func @fold_mulr() -> !ap.real {
  %a = ap.rconstant 2 / 3 : !ap.real
  %b = ap.rconstant 3 / 4 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 1 / 2 : !ap.real
  %c = ap.mulr %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_divr
func.func @fold_divr() -> !ap.real {
  %a = ap.rconstant 1 / 2 : !ap.real
  %b = ap.rconstant 3 / 4 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 2 / 3 : !ap.real
  %c = ap.divr %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_negr
func.func @fold_negr() -> !ap.real {
  %a = ap.rconstant 3 / 7 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant -3 / 7 : !ap.real
  %b = ap.negr %a : !ap.real
  // CHECK: return %[[C]]
  return %b : !ap.real
}

// CHECK-LABEL: func.func @fold_absr
func.func @fold_absr() -> !ap.real {
  %a = ap.rconstant -3 / 7 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 3 / 7 : !ap.real
  %b = ap.absr %a : !ap.real
  // CHECK: return %[[C]]
  return %b : !ap.real
}

// CHECK-LABEL: func.func @fold_minr
func.func @fold_minr() -> !ap.real {
  %a = ap.rconstant 1 / 3 : !ap.real
  %b = ap.rconstant 1 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 1 / 3 : !ap.real
  %c = ap.minr %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_maxr
func.func @fold_maxr() -> !ap.real {
  %a = ap.rconstant 1 / 3 : !ap.real
  %b = ap.rconstant 1 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 1 / 2 : !ap.real
  %c = ap.maxr %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_powr
func.func @fold_powr() -> !ap.real {
  %a = ap.rconstant 2 / 3 : !ap.real
  %e = ap.constant 3 : !ap.int
  // CHECK: %[[C:.+]] = ap.rconstant 8 / 27 : !ap.real
  %c = ap.powr %a, %e : !ap.real, !ap.int -> !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_powr_zero
func.func @fold_powr_zero() -> !ap.real {
  %a = ap.rconstant 2 / 3 : !ap.real
  %e = ap.constant 0 : !ap.int
  // CHECK: %[[C:.+]] = ap.rconstant 1 / 1 : !ap.real
  %c = ap.powr %a, %e : !ap.real, !ap.int -> !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_powr_negative
func.func @fold_powr_negative() -> !ap.real {
  %a = ap.rconstant 2 / 3 : !ap.real
  %e = ap.constant -2 : !ap.int
  // CHECK: %[[C:.+]] = ap.rconstant 9 / 4 : !ap.real
  %c = ap.powr %a, %e : !ap.real, !ap.int -> !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_cmpr_lt
func.func @fold_cmpr_lt() -> i1 {
  %a = ap.rconstant 1 / 3 : !ap.real
  %b = ap.rconstant 1 / 2 : !ap.real
  // CHECK: %[[C:.+]] = arith.constant true
  %c = ap.cmpr lt, %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : i1
}

// CHECK-LABEL: func.func @fold_cmpr_gt_false
func.func @fold_cmpr_gt_false() -> i1 {
  %a = ap.rconstant 1 / 3 : !ap.real
  %b = ap.rconstant 1 / 2 : !ap.real
  // CHECK: %[[C:.+]] = arith.constant false
  %c = ap.cmpr gt, %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : i1
}

// CHECK-LABEL: func.func @fold_cmpr_ne
func.func @fold_cmpr_ne() -> i1 {
  %a = ap.rconstant 1 / 3 : !ap.real
  %b = ap.rconstant 1 / 2 : !ap.real
  // CHECK: %[[C:.+]] = arith.constant true
  %c = ap.cmpr ne, %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : i1
}

// CHECK-LABEL: func.func @fold_cmpr_eq
// Equality after GCD reduction: 2/4 == 1/2.
func.func @fold_cmpr_eq() -> i1 {
  %a = ap.rconstant 2 / 4 : !ap.real
  %b = ap.rconstant 1 / 2 : !ap.real
  // CHECK: %[[C:.+]] = arith.constant true
  %c = ap.cmpr eq, %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : i1
}

// Cross-domain folds

// CHECK-LABEL: func.func @fold_int_to_real
func.func @fold_int_to_real() -> !ap.real {
  %a = ap.constant 42 : !ap.int
  // CHECK: %[[C:.+]] = ap.rconstant 42 / 1 : !ap.real
  %r = ap.int_to_real %a : !ap.int -> !ap.real
  // CHECK: return %[[C]]
  return %r : !ap.real
}

// CHECK-LABEL: func.func @fold_real_to_int_floor
func.func @fold_real_to_int_floor() -> !ap.int {
  %r = ap.rconstant 7 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.constant 3 : !ap.int
  %i = ap.real_to_int %r {rounding_mode = #ap<rounding_mode floor>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// CHECK-LABEL: func.func @fold_real_to_int_ceil
func.func @fold_real_to_int_ceil() -> !ap.int {
  %r = ap.rconstant 7 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.constant 4 : !ap.int
  %i = ap.real_to_int %r {rounding_mode = #ap<rounding_mode ceil>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// CHECK-LABEL: func.func @fold_real_to_int_truncate_neg
func.func @fold_real_to_int_truncate_neg() -> !ap.int {
  %r = ap.rconstant -7 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.constant -3 : !ap.int
  %i = ap.real_to_int %r {rounding_mode = #ap<rounding_mode truncate>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// CHECK-LABEL: func.func @fold_cross_domain_chain
// int -> real -> arithmetic -> int.
func.func @fold_cross_domain_chain() -> !ap.int {
  %a = ap.constant 6 : !ap.int
  %r = ap.int_to_real %a : !ap.int -> !ap.real
  %half = ap.rconstant 1 / 2 : !ap.real
  %prod = ap.mulr %r, %half : !ap.real
  // CHECK: %[[C:.+]] = ap.constant 3 : !ap.int
  %i = ap.real_to_int %prod {rounding_mode = #ap<rounding_mode floor>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// Integer edge cases

// CHECK-LABEL: func.func @fold_addi_zeros
func.func @fold_addi_zeros() -> !ap.int {
  %a = ap.constant 0 : !ap.int
  %b = ap.constant 0 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 0 : !ap.int
  %c = ap.addi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_muli_by_zero
func.func @fold_muli_by_zero() -> !ap.int {
  %a = ap.constant 999 : !ap.int
  %b = ap.constant 0 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 0 : !ap.int
  %c = ap.muli %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_negi_zero
func.func @fold_negi_zero() -> !ap.int {
  %a = ap.constant 0 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 0 : !ap.int
  %b = ap.negi %a : !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %b : !ap.int
}

// CHECK-LABEL: func.func @fold_powi_one_exp
func.func @fold_powi_one_exp() -> !ap.int {
  %a = ap.constant 42 : !ap.int
  %b = ap.constant 1 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 42 : !ap.int
  %c = ap.powi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_shri_all_bits
// Shifting all bits out of a positive value gives 0.
func.func @fold_shri_all_bits() -> !ap.int {
  %a = ap.constant 255 : !ap.int
  %b = ap.constant 100 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 0 : !ap.int
  %c = ap.shri %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_shri_all_bits_neg
// Shifting all bits out of a negative value gives -1.
func.func @fold_shri_all_bits_neg() -> !ap.int {
  %a = ap.constant -42 : !ap.int
  %b = ap.constant 100 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant -1 : !ap.int
  %c = ap.shri %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_floordivi_neg_both
// floor(-7 / -2) = floor(3.5) = 3.
func.func @fold_floordivi_neg_both() -> !ap.int {
  %a = ap.constant -7 : !ap.int
  %b = ap.constant -2 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 3 : !ap.int
  %c = ap.floordivi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_ceildivi_neg_both
// ceil(-7 / -2) = ceil(3.5) = 4.
func.func @fold_ceildivi_neg_both() -> !ap.int {
  %a = ap.constant -7 : !ap.int
  %b = ap.constant -2 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 4 : !ap.int
  %c = ap.ceildivi %a, %b : !ap.int, !ap.int -> !ap.int
  // CHECK: return %[[C]]
  return %c : !ap.int
}

// CHECK-LABEL: func.func @fold_constrain_boundary_hi
// Value at the exact upper boundary of a constraint range.
func.func @fold_constrain_boundary_hi() -> !ap.int<0 to 255> {
  %a = ap.constant 255 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 255 : !ap.int<0 to 255>
  %c = ap.constrain %a : !ap.int to !ap.int<0 to 255>
  // CHECK: return %[[C]]
  return %c : !ap.int<0 to 255>
}

// CHECK-LABEL: func.func @fold_constrain_boundary_lo
// Value at the exact lower boundary of a constraint range.
func.func @fold_constrain_boundary_lo() -> !ap.int<0 to 255> {
  %a = ap.constant 0 : !ap.int
  // CHECK: %[[C:.+]] = ap.constant 0 : !ap.int<0 to 255>
  %c = ap.constrain %a : !ap.int to !ap.int<0 to 255>
  // CHECK: return %[[C]]
  return %c : !ap.int<0 to 255>
}

// Real edge cases

// CHECK-LABEL: func.func @fold_subr_to_zero
func.func @fold_subr_to_zero() -> !ap.real {
  %a = ap.rconstant 3 / 7 : !ap.real
  %b = ap.rconstant 3 / 7 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 0 / 1 : !ap.real
  %c = ap.subr %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_negr_negative
// Double negation.
func.func @fold_negr_negative() -> !ap.real {
  %a = ap.rconstant -3 / 7 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 3 / 7 : !ap.real
  %b = ap.negr %a : !ap.real
  // CHECK: return %[[C]]
  return %b : !ap.real
}

// CHECK-LABEL: func.func @fold_divr_negative
// Division by a negative rational.
func.func @fold_divr_negative() -> !ap.real {
  %a = ap.rconstant 1 / 2 : !ap.real
  %b = ap.rconstant -3 / 4 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant -2 / 3 : !ap.real
  %c = ap.divr %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_powr_one_exp
func.func @fold_powr_one_exp() -> !ap.real {
  %a = ap.rconstant 5 / 3 : !ap.real
  %e = ap.constant 1 : !ap.int
  // CHECK: %[[C:.+]] = ap.rconstant 5 / 3 : !ap.real
  %c = ap.powr %a, %e : !ap.real, !ap.int -> !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// CHECK-LABEL: func.func @fold_large_rational
// Large numerator/denominator with GCD reduction: sum to 1/1.
func.func @fold_large_rational() -> !ap.real {
  %a = ap.rconstant 999999999 / 1000000000 : !ap.real
  %b = ap.rconstant 1 / 1000000000 : !ap.real
  // CHECK: %[[C:.+]] = ap.rconstant 1 / 1 : !ap.real
  %c = ap.addr %a, %b : !ap.real
  // CHECK: return %[[C]]
  return %c : !ap.real
}

// Rounding mode edge cases

// CHECK-LABEL: func.func @fold_real_to_int_exact
// Exact integer division produces same result for all rounding modes.
func.func @fold_real_to_int_exact() -> !ap.int {
  %r = ap.rconstant 6 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.constant 3 : !ap.int
  %i = ap.real_to_int %r {rounding_mode = #ap<rounding_mode floor>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// CHECK-LABEL: func.func @fold_real_to_int_floor_neg
// floor(-3.5) = -4.
func.func @fold_real_to_int_floor_neg() -> !ap.int {
  %r = ap.rconstant -7 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.constant -4 : !ap.int
  %i = ap.real_to_int %r {rounding_mode = #ap<rounding_mode floor>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// CHECK-LABEL: func.func @fold_real_to_int_ceil_neg
// ceil(-3.5) = -3.
func.func @fold_real_to_int_ceil_neg() -> !ap.int {
  %r = ap.rconstant -7 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.constant -3 : !ap.int
  %i = ap.real_to_int %r {rounding_mode = #ap<rounding_mode ceil>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// CHECK-LABEL: func.func @fold_real_to_int_nearest_tie_pos
// nearest(1.5) = 2 (tie rounds toward +inf).
func.func @fold_real_to_int_nearest_tie_pos() -> !ap.int {
  %r = ap.rconstant 3 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.constant 2 : !ap.int
  %i = ap.real_to_int %r {rounding_mode = #ap<rounding_mode nearest>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// CHECK-LABEL: func.func @fold_real_to_int_nearest_tie_neg
// nearest(-1.5) = -1 (tie rounds toward +inf, not away from zero).
func.func @fold_real_to_int_nearest_tie_neg() -> !ap.int {
  %r = ap.rconstant -3 / 2 : !ap.real
  // CHECK: %[[C:.+]] = ap.constant -1 : !ap.int
  %i = ap.real_to_int %r {rounding_mode = #ap<rounding_mode nearest>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// CHECK-LABEL: func.func @fold_real_to_int_nearest_no_tie
// nearest(5/3) = nearest(1.667) = 2.
func.func @fold_real_to_int_nearest_no_tie() -> !ap.int {
  %r = ap.rconstant 5 / 3 : !ap.real
  // CHECK: %[[C:.+]] = ap.constant 2 : !ap.int
  %i = ap.real_to_int %r {rounding_mode = #ap<rounding_mode nearest>} : !ap.real -> !ap.int
  // CHECK: return %[[C]]
  return %i : !ap.int
}

// Negative tests

// CHECK-LABEL: func.func @no_fold_divi_by_zero
func.func @no_fold_divi_by_zero(%a: !ap.int) -> !ap.int {
  %zero = ap.constant 0 : !ap.int
  // CHECK: ap.divi
  %c = ap.divi %a, %zero : !ap.int, !ap.int -> !ap.int
  return %c : !ap.int
}

// CHECK-LABEL: func.func @no_fold_divr_by_zero
func.func @no_fold_divr_by_zero(%a: !ap.real) -> !ap.real {
  %zero = ap.rconstant 0 / 1 : !ap.real
  // CHECK: ap.divr
  %c = ap.divr %a, %zero : !ap.real
  return %c : !ap.real
}

// CHECK-LABEL: func.func @no_fold_non_constant
func.func @no_fold_non_constant(%a: !ap.int, %b: !ap.int) -> !ap.int {
  // CHECK: ap.addi
  %c = ap.addi %a, %b : !ap.int, !ap.int -> !ap.int
  return %c : !ap.int
}

// CHECK-LABEL: func.func @no_fold_non_constant_real
func.func @no_fold_non_constant_real(%a: !ap.real, %b: !ap.real) -> !ap.real {
  // CHECK: ap.addr
  %c = ap.addr %a, %b : !ap.real
  return %c : !ap.real
}
