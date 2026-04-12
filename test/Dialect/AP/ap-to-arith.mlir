// RUN: %sl-opt --ap-propagate-constraints --canonicalize --ap-to-arith --canonicalize %s | FileCheck %s

// Addition: [0, 255] + [0, 255] -> [0, 510], lowered to i10.
// CHECK-LABEL: func.func @addi
// CHECK-SAME: (%{{.*}}: i9, %{{.*}}: i9) -> i10
// CHECK: arith.extsi
// CHECK: arith.addi %{{.*}}, %{{.*}} : i10
func.func @addi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %sum = ap.addi %ac, %bc : !ap.int
  return %sum : !ap.int
}

// Subtraction: [0, 10] - [0, 5] -> [-5, 10], lowered to i5.
// CHECK-LABEL: func.func @subi
// CHECK: arith.subi %{{.*}}, %{{.*}} : i5
func.func @subi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c5 = ap.constant 5 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %ac = ap.constrain %a, [%c0, %c10] : !ap.int
  %bc = ap.constrain %b, [%c0, %c5] : !ap.int
  %diff = ap.subi %ac, %bc : !ap.int
  return %diff : !ap.int
}

// Negation: negi([0, 255]) -> [-255, 0], lowered to i9.
// CHECK-LABEL: func.func @negi
// CHECK: arith.subi %{{.*}}, %{{.*}} : i9
func.func @negi(%a: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %neg = ap.negi %ac : !ap.int
  return %neg : !ap.int
}

// extsi(i8): [-128, 127], lowered to i8 (identity).
// CHECK-LABEL: func.func @extsi
// CHECK-SAME: (%{{.*}}: i8) -> i8
// CHECK-NOT: ap.
// CHECK: return %{{.*}} : i8
func.func @extsi(%x: i8) -> !ap.int {
  %e = ap.extsi %x : i8 -> !ap.int
  return %e : !ap.int
}

// Comparison: lowered to arith.cmpi.
// CHECK-LABEL: func.func @cmpi
// CHECK: arith.cmpi slt, %{{.*}}, %{{.*}} : i9
func.func @cmpi(%a: !ap.int, %b: !ap.int) -> i1 {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %r = ap.cmpi lt, %ac, %bc : !ap.int
  return %r : i1
}

// Unconstrained values are not lowered.
// CHECK-LABEL: func.func @unconstrained
// CHECK-SAME: (%{{.*}}: !ap.int, %{{.*}}: !ap.int) -> !ap.int
// CHECK: ap.addi
func.func @unconstrained(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %sum = ap.addi %a, %b : !ap.int
  return %sum : !ap.int
}

// to_index: lowered to arith.index_cast.
// CHECK-LABEL: func.func @to_index
// CHECK: arith.index_cast %{{.*}} : i9 to index
func.func @to_index(%a: !ap.int) -> index {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %idx = ap.to_index %ac : !ap.int -> index
  return %idx : index
}

// Modulo: [0, 9] from modi(_, [1, 10]).
// CHECK-LABEL: func.func @modi
// CHECK: arith.remsi
// CHECK: arith.select
func.func @modi(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c100 = ap.constant 100 : !ap.int
  %c1 = ap.constant 1 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %ac = ap.constrain %a, [%c0, %c100] : !ap.int
  %bc = ap.constrain %b, [%c1, %c10] : !ap.int
  %m = ap.modi %ac, %bc : !ap.int
  return %m : !ap.int
}

// Negative range: [-128, 127] -> i8.
// CHECK-LABEL: func.func @negative_range
// CHECK-SAME: (%{{.*}}: i8) -> i8
func.func @negative_range(%a: !ap.int) -> !ap.int {
  %cn128 = ap.constant -128 : !ap.int
  %c127 = ap.constant 127 : !ap.int
  %ac = ap.constrain %a, [%cn128, %c127] : !ap.int
  return %ac : !ap.int
}

// Single value constraint: {42} -> i7 (minimum to hold 42 signed).
// CHECK-LABEL: func.func @single_value
// CHECK-SAME: (%{{.*}}: i7) -> i7
func.func @single_value(%a: !ap.int) -> !ap.int {
  %c42 = ap.constant 42 : !ap.int
  %ac = ap.constrain %a, {%c42} : !ap.int
  return %ac : !ap.int
}

// Absolute value: lowered to select.
// CHECK-LABEL: func.func @absi
// CHECK: arith.cmpi slt
// CHECK: arith.select
func.func @absi(%a: !ap.int) -> !ap.int {
  %cn10 = ap.constant -10 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %ac = ap.constrain %a, [%cn10, %c10] : !ap.int
  %abs = ap.absi %ac : !ap.int
  return %abs : !ap.int
}

// Chain: addi result feeds subi. Width mismatches handled by extsi.
// CHECK-LABEL: func.func @chain
// CHECK: arith.addi
// CHECK: arith.subi
func.func @chain(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %bc = ap.constrain %b, [%c0, %c255] : !ap.int
  %sum = ap.addi %ac, %bc : !ap.int
  %diff = ap.subi %sum, %ac : !ap.int
  return %diff : !ap.int
}

// index_cast: index -> ap.int, lowered to arith.index_cast.
// CHECK-LABEL: func.func @index_cast
// CHECK: arith.index_cast %{{.*}} : index to i9
func.func @index_cast(%idx: index) -> !ap.int {
  %v = ap.index_cast %idx : index -> !ap.int
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %vc = ap.constrain %v, [%c0, %c255] : !ap.int
  return %vc : !ap.int
}

// trunci: ap.int -> i4, lowered to arith.trunci.
// CHECK-LABEL: func.func @trunci
// CHECK: arith.trunci %{{.*}} : i9 to i4
func.func @trunci(%a: !ap.int) -> i4 {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %t = ap.trunci %ac : !ap.int -> i4
  return %t : i4
}

// Constant without arithmetic: just lowered to arith.constant.
// Width is i8 (covers [0, 100]).
// CHECK-LABEL: func.func @constant_only
// CHECK-NOT: ap.
// CHECK: %[[C:.*]] = arith.constant 42 : i8
// CHECK: return %[[C]] : i8
func.func @constant_only() -> !ap.int {
  %c42 = ap.constant 42 : !ap.int
  %c0 = ap.constant 0 : !ap.int
  %c100 = ap.constant 100 : !ap.int
  %r = ap.constrain %c42, [%c0, %c100] : !ap.int
  return %r : !ap.int
}

// Partial: one arg constrained, one not. Nothing lowers since the addi
// can't be fully converted.
// CHECK-LABEL: func.func @partial_lower
// CHECK-SAME: (%{{.*}}: !ap.int, %{{.*}}: !ap.int) -> !ap.int
// CHECK: ap.addi
func.func @partial_lower(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ac = ap.constrain %a, [%c0, %c255] : !ap.int
  %sum = ap.addi %ac, %b : !ap.int
  return %sum : !ap.int
}

// extui: unsigned extension preserved.
// CHECK-LABEL: func.func @extui
// CHECK-SAME: (%{{.*}}: i8) -> i9
// CHECK: arith.extui %{{.*}} : i8 to i9
func.func @extui(%x: i8) -> !ap.int {
  %e = ap.extui %x : i8 -> !ap.int
  %c0 = ap.constant 0 : !ap.int
  %c255 = ap.constant 255 : !ap.int
  %ec = ap.constrain %e, [%c0, %c255] : !ap.int
  return %ec : !ap.int
}
