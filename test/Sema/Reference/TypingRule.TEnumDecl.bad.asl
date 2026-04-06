// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
constant GREEN = 1;
type Color of enumeration { GREEN, ORANGE, RED }; // Illegal: GREEN already declared.
