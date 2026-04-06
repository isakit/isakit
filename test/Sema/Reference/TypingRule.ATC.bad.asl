// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func TypeAssertions()
begin
    var A: bit;
    let B: integer = A as integer; // Illegal: bit cannot be an integer.
end;
