// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
// Illegal: collection types are not allowed as arguments.
func arguments(b: collection {a: bits(7)})
begin pass; end;
