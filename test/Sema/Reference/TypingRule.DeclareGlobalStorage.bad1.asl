// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
let x = 5;
// Illegal: initializing expression must be constant-time.
config c : integer{1..5} = x;
