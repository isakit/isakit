// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
constant A = 1 << 10;
let a = ARBITRARY: integer {1..A};
var b = (a * a) + 2;
