// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
var A: integer;

// Illegal: `A` is also declared as a global storage element.
func parameterized{A}(x: bits(A)) begin pass; end;
