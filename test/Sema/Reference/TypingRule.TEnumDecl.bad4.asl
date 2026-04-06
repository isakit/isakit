// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
type Color of enumeration { GREEN, ORANGE, RED };
type Status of enumeration { OK, RED }; // Illegal: RED already declared.
