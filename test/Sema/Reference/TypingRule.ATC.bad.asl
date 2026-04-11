// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func TypeAssertions()
begin
    var A: bit;
    let B: integer = A as integer; // Illegal: bit cannot be an integer.
end;
