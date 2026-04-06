// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
let w: integer{1..2} = 2;
// The static environment remembers w = 2.
var x: bits(w) = '11';
