// RUN: %sl-opt --split-input-file --verify-diagnostics %s

// -----

// Constrain with no exact values or ranges.
func.func @constrain_empty(%a: !ap.int) {
  // expected-error @+1 {{'ap.constrain' op requires at least one exact value or range}}
  %0 = ap.constrain %a : !ap.int
  return
}
