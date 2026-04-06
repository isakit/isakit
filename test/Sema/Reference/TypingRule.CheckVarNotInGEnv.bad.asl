// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
var RED: integer;

type Color of enumeration {RED, GREEN, BLUE};
