// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
// Illegal: pending constraints require an initializing expression.
var c_inherited_illegal : integer{};
