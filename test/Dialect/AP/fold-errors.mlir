// RUN: %sl-opt --split-input-file --canonicalize --verify-diagnostics %s

// Negative value cannot be converted to index.
func.func @to_index_negative() -> index {
  %a = ap.constant -1 : !ap.int
  // expected-error @+1 {{cannot convert negative integer to index}}
  %idx = ap.to_index %a : !ap.int -> index
  return %idx : index
}
