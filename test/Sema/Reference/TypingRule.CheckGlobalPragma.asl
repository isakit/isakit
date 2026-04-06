// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
var x = 5;
pragma good_pragma 1, (2==3), x;
