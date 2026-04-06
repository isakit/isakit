// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
var g = foo(5);

func foo(x: integer) => integer
begin
    return g + x;
end;
