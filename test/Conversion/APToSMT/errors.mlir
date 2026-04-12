// RUN: %sl-opt --ap-to-smt %s -verify-diagnostics -split-input-file

// Real ops are not supported.
func.func @real_not_supported() -> !ap.real {
  // expected-error @+1 {{lowering of !ap.real to SMT is not supported}}
  %r = ap.rconstant 3 / 7 : !ap.real
  return %r : !ap.real
}

// -----

// powi is unsupported in BV mode.
func.func @powi_bv(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c0 = ap.constant 0 : !ap.int
  %c127 = ap.constant 127 : !ap.int
  %ac = ap.constrain %a, [%c0, %c127] : !ap.int
  %bc = ap.constrain %b, [%c0, %c127] : !ap.int
  // expected-error @+1 {{unsupported AP op for SMT bitvector lowering}}
  %r = ap.powi %ac, %bc : !ap.int
  %rc = ap.constrain %r, [%c0, %c127] : !ap.int
  return %rc : !ap.int
}

// -----

// powi is unsupported in Int mode.
func.func @powi_int(%a: !ap.int, %b: !ap.int) -> !ap.int {
  // expected-error @+1 {{unsupported AP op for SMT integer lowering}}
  %r = ap.powi %a, %b : !ap.int
  return %r : !ap.int
}

// -----

// shli is unsupported in Int mode.
func.func @shli_int(%a: !ap.int, %b: !ap.int) -> !ap.int {
  // expected-error @+1 {{unsupported AP op for SMT integer lowering}}
  %r = ap.shli %a, %b : !ap.int
  return %r : !ap.int
}

// -----

// shri is unsupported in Int mode.
func.func @shri_int(%a: !ap.int, %b: !ap.int) -> !ap.int {
  // expected-error @+1 {{unsupported AP op for SMT integer lowering}}
  %r = ap.shri %a, %b : !ap.int
  return %r : !ap.int
}
