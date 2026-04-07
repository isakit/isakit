// RUN: %asl-opt %s --verify-diagnostics --split-input-file

// Verify that concat width must match.
func.func @bad_concat(%a : !asl.bits<16>, %b : !asl.bits<16>) {
  // expected-error @+1 {{result width must equal sum of operand widths}}
  %r = asl.concat %a, %b : !asl.bits<16>, !asl.bits<16> -> !asl.bits<64>
  return
}

// -----

// Verify that zero_extend requires wider result.
func.func @bad_zero_extend(%a : !asl.bits<64>) {
  // expected-error @+1 {{result width must be >= input width for zero_extend}}
  %r = asl.zero_extend %a : !asl.bits<64> -> !asl.bits<32>
  return
}

// -----

// Verify that sign_extend requires wider result.
func.func @bad_sign_extend(%a : !asl.bits<64>) {
  // expected-error @+1 {{result width must be >= input width for sign_extend}}
  %r = asl.sign_extend %a : !asl.bits<64> -> !asl.bits<32>
  return
}

// -----

// Verify that truncate requires narrower result.
func.func @bad_truncate(%a : !asl.bits<32>) {
  // expected-error @+1 {{result width must be <= input width for truncate}}
  %r = asl.truncate %a : !asl.bits<32> -> !asl.bits<64>
  return
}

// -----

// Verify that set_bit value must be bits<1>.
func.func @bad_set_bit(%x : !asl.bits<32>, %i : !asl.int, %v : !asl.bits<8>) {
  // expected-error @+1 {{value must be !asl.bits<1>}}
  %r = asl.set_bit %x, %i, %v : !asl.bits<32>, !asl.bits<8> -> !asl.bits<32>
  return
}

// -----

// Verify that call to undefined function errors.
func.func @bad_call() {
  // expected-error @+1 {{'nonexistent' does not reference a valid function}}
  call @nonexistent() : () -> ()
  return
}
