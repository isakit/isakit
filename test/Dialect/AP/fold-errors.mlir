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
