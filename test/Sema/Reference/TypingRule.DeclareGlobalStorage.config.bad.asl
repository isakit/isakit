// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
// Illegal: pending constraints are not allowed for configuration storage elements.
config c_inherited_constrained : integer{} = 5;
