// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
func TypeAssertions()
begin
    var A: bit;
    let B: integer = A as integer; // Illegal: bit cannot be an integer.
end;
