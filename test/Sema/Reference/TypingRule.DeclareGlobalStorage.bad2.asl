// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
let x = 5;
// Illegal: expressions in type annotation must be constant-time.
config c : integer{1..x} = 2;
