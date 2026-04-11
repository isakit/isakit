// RUN: %sl-opt --split-input-file --verify-diagnostics %s

// -----

// Constraint range lo > hi.
func.func @range_lo_gt_hi(
  // expected-error @+1 {{constraint range lo (5) must be <= hi (3)}}
  %a: !ap.int<5 to 3>
) {
  return
}

// -----

// Constraint ranges not sorted.
func.func @ranges_unsorted(
  // expected-error @+1 {{constraint ranges must be sorted and non-overlapping}}
  %a: !ap.int<10, 5>
) {
  return
}

// -----

// Constraint ranges overlapping.
func.func @ranges_overlapping(
  // expected-error @+1 {{constraint ranges must be sorted and non-overlapping}}
  %a: !ap.int<0 to 10, 5 to 20>
) {
  return
}

// -----

// Constrain result must be constrained.
func.func @constrain_unconstrained(%a: !ap.int) {
  // expected-error @+1 {{'ap.constrain' op result type must be constrained}}
  %0 = ap.constrain %a : !ap.int to !ap.int
  return
}

// -----

// Relax result must be unconstrained.
func.func @relax_constrained(%a: !ap.int<0 to 255>) {
  // expected-error @+1 {{'ap.relax' op result type must be unconstrained}}
  %0 = ap.relax %a : !ap.int<0 to 255> to !ap.int<0 to 127>
  return
}
