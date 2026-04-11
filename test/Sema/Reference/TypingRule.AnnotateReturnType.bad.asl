// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error

// Illegal: collection types are not allowed as return types.
func returns_value() => collection { foo: bits(32)};
begin
    return ARBITRARY: collection { foo: bits(32)};
end;
