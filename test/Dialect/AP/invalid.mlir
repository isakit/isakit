// RUN: isakit-opt %s --split-input-file --verify-diagnostics

func.func @bits_cmp_order(%x: !ap.bits, %y: !ap.bits) -> i1 {
  // expected-error @+1 {{expects the predicate eq or ne}}
  %0 = ap.bits.cmp lt, %x, %y
  return %0 : i1
}

// -----

func.func @empty_concat() -> !ap.bits {
  // expected-error @+1 {{expects at least one input}}
  %0 = "ap.bits.concat"() : () -> !ap.bits
  return %0 : !ap.bits
}

// -----

func.func @odd_bounds(%x: !ap.int) -> !ap.int {
  // expected-error @+1 {{expects at least one range of two bounds}}
  %0 = "ap.int.assume"(%x, %x) : (!ap.int, !ap.int) -> !ap.int
  return %0 : !ap.int
}

// -----

func.func @zero_denominator() -> !ap.real {
  // expected-error @+1 {{expected a positive denominator}}
  %0 = ap.real.constant 1/0
  return %0 : !ap.real
}

// -----

func.func @index_constant() -> !ap.bits {
  // expected-error @+1 {{invalid kind of type specified}}
  %0 = ap.bits.constant 5 : index
  return %0 : !ap.bits
}

// -----

func.func @too_wide() -> !ap.bits {
  // expected-error @+1 {{value does not fit in 'i4'}}
  %0 = ap.bits.constant 16 : i4
  return %0 : !ap.bits
}

// -----

func.func @signed_constant() -> !ap.bits {
  // expected-error @+1 {{expects a signless integer attribute}}
  %0 = "ap.bits.constant"() <{value = 5 : si4}> : () -> !ap.bits
  return %0 : !ap.bits
}
