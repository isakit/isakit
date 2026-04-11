// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
var g = foo(5);

func foo(x: integer) => integer
begin
    return g + x;
end;
