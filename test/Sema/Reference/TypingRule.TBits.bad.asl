// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
func foo(I: integer)
begin
    var R: bits(I); // illegal: I is unconstrained.
end;
