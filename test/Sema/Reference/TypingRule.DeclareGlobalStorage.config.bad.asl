// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
// Illegal: pending constraints are not allowed for configuration storage elements.
config c_inherited_constrained : integer{} = 5;
