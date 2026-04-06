// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
var RED: integer;

type Color of enumeration {RED, GREEN, BLUE};
