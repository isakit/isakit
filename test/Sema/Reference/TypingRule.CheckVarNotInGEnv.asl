// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type Color of enumeration {RED, GREEN, BLUE};

var x: integer;
