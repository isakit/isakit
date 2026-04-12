// RUN: %sl-opt --var-to-llvm %s -verify-diagnostics

// Non-constant initializer should produce an error.
// expected-error @+1 {{initializer must be a constant for LLVM lowering}}
var.global @bad : i32 = {
  %a = arith.constant 1 : i32
  %b = arith.constant 2 : i32
  %c = arith.addi %a, %b : i32
  var.yield %c : i32
}
