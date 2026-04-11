// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
let x = 5;
// Illegal: expressions in type annotation must be constant-time.
config c : integer{1..x} = 2;
