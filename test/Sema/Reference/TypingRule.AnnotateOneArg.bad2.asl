// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
// Illegal: collection types are not allowed as arguments.
func arguments(b: collection {a: bits(7)})
begin pass; end;
