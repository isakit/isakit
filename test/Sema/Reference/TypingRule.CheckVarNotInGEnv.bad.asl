// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
var RED: integer;

type Color of enumeration {RED, GREEN, BLUE};
