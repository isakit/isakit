// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
// Illegal: pending constraints require an initializing expression.
var c_inherited_illegal : integer{};
