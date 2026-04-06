// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *

// Illegal: collection types are not allowed as return types.
func returns_value() => collection { foo: bits(32)};
begin
    return ARBITRARY: collection { foo: bits(32)};
end;
