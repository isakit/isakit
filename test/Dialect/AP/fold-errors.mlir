// RUN: %sl-opt --split-input-file --canonicalize --verify-diagnostics %s

// -----

// Constant value out of range for constraint.
func.func @constrain_oob() -> !ap.int<0 to 255> {
  %a = ap.constant 300 : !ap.int
  // expected-error @+1 {{constant value 300 does not satisfy constraint '!ap.int<0 to 255>'}}
  %c = ap.constrain %a : !ap.int to !ap.int<0 to 255>
  return %c : !ap.int<0 to 255>
}

// -----

// Negative value out of range for non-negative constraint.
func.func @constrain_negative() -> !ap.int<0 to 255> {
  %a = ap.constant -1 : !ap.int
  // expected-error @+1 {{constant value -1 does not satisfy constraint '!ap.int<0 to 255>'}}
  %c = ap.constrain %a : !ap.int to !ap.int<0 to 255>
  return %c : !ap.int<0 to 255>
}

// -----

// Value not in discrete constraint set.
func.func @constrain_discrete() -> !ap.int<32, 64> {
  %a = ap.constant 48 : !ap.int
  // expected-error @+1 {{constant value 48 does not satisfy constraint '!ap.int<32, 64>'}}
  %c = ap.constrain %a : !ap.int to !ap.int<32, 64>
  return %c : !ap.int<32, 64>
}

// -----

// Value one past the upper boundary.
func.func @constrain_boundary_plus_one() -> !ap.int<0 to 255> {
  %a = ap.constant 256 : !ap.int
  // expected-error @+1 {{constant value 256 does not satisfy constraint '!ap.int<0 to 255>'}}
  %c = ap.constrain %a : !ap.int to !ap.int<0 to 255>
  return %c : !ap.int<0 to 255>
}

// -----

// Constraint violation detected after arithmetic fold.
func.func @constrain_after_arith() -> !ap.int<0 to 255> {
  %a = ap.constant 200 : !ap.int
  %b = ap.constant 100 : !ap.int
  %c = ap.addi %a, %b : !ap.int, !ap.int -> !ap.int
  // expected-error @+1 {{constant value 300 does not satisfy constraint '!ap.int<0 to 255>'}}
  %d = ap.constrain %c : !ap.int to !ap.int<0 to 255>
  return %d : !ap.int<0 to 255>
}

// -----

// Value falls in gap between disjoint ranges.
func.func @constrain_disjoint_gap() -> !ap.int<0 to 7, 16 to 23> {
  %a = ap.constant 10 : !ap.int
  // expected-error @+1 {{constant value 10 does not satisfy constraint '!ap.int<0 to 7, 16 to 23>'}}
  %c = ap.constrain %a : !ap.int to !ap.int<0 to 7, 16 to 23>
  return %c : !ap.int<0 to 7, 16 to 23>
}
