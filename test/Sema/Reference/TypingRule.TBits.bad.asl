// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func foo(I: integer)
begin
    var R: bits(I); // illegal: I is unconstrained.
end;
