// RUN: %sl-opt --split-input-file --verify-diagnostics %s

func.func @concat_no_operands() -> !dyn.bits {
  // expected-error @+1 {{'dyn.concat' op requires 1 or more operands}}
  %0 = "dyn.concat"() : () -> !dyn.bits
  return %0 : !dyn.bits
}
