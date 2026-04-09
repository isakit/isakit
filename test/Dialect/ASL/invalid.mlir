// RUN: %asl-opt %s --verify-diagnostics --split-input-file

// Verify that concat width must match.
func.func @bad_concat(%a : i16, %b : i16) {
  // expected-error @+1 {{result width must equal sum of operand widths}}
  %r = asl.concat %a, %b : i16, i16 -> i64
  return
}

// -----

// Verify that zero_extend requires wider result.
func.func @bad_zero_extend(%a : i64) {
  // expected-error @+1 {{result width must be >= input width for zero_extend}}
  %r = asl.zero_extend %a : i64 -> i32
  return
}

// -----

// Verify that sign_extend requires wider result.
func.func @bad_sign_extend(%a : i64) {
  // expected-error @+1 {{result width must be >= input width for sign_extend}}
  %r = asl.sign_extend %a : i64 -> i32
  return
}

// -----

// Verify that truncate requires narrower result.
func.func @bad_truncate(%a : i32) {
  // expected-error @+1 {{result width must be <= input width for truncate}}
  %r = asl.truncate %a : i32 -> i64
  return
}

// -----

// Verify that set_bit value must be bits<1>.
func.func @bad_set_bit(%x : i32, %i : !asl.int, %v : i8) {
  // expected-error @+1 {{value must be i1}}
  %r = asl.set_bit %x, %i, %v : i32, i8 -> i32
  return
}

// -----

// Verify that call to undefined function errors.
func.func @bad_call() {
  // expected-error @+1 {{'nonexistent' does not reference a valid function}}
  call @nonexistent() : () -> ()
  return
}
