// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type T1 of integer;
type T2 of T1;
type T3 of (integer, T2);
