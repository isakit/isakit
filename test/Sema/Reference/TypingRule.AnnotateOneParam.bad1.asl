// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
var A: integer;

// Illegal: `A` is also declared as a global storage element.
func parameterized{A}(x: bits(A)) begin pass; end;
