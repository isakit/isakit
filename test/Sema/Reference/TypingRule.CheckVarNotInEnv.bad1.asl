// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func foo{A}(bv: bits(A), A: integer) begin pass; end;
