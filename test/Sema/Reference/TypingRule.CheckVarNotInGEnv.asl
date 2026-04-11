// RUN: %aslc --type-check-only %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type Color of enumeration {RED, GREEN, BLUE};

var x: integer;
