// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
type Color of enumeration { GREEN, ORANGE, RED };
type Status of enumeration { OK, RED }; // Illegal: RED already declared.
