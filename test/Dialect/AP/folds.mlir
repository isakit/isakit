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

// Conversion folds

// CHECK-LABEL: func.func @fold_extsi
func.func @fold_extsi() -> !ap.int {
  %hw = arith.constant 42 : i32
  // CHECK: %[[C:.+]] = ap.constant 42 : !ap.int
  %ap = ap.extsi %hw : i32 -> !ap.int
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

// CHECK-LABEL: func.func @no_fold_divi_by_zero
// Division by zero should not fold.
func.func @no_fold_divi_by_zero(%a: !ap.int) -> !ap.int {
  %zero = ap.constant 0 : !ap.int
  // CHECK: ap.divi
  %c = ap.divi %a, %zero : !ap.int, !ap.int -> !ap.int
  return %c : !ap.int
}

// CHECK-LABEL: func.func @no_fold_non_constant
// Non-constant operands should not fold.
func.func @no_fold_non_constant(%a: !ap.int, %b: !ap.int) -> !ap.int {
  // CHECK: ap.addi
  %c = ap.addi %a, %b : !ap.int, !ap.int -> !ap.int
  return %c : !ap.int
}
