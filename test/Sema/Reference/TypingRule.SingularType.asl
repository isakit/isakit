// RUN: %aslkit --sema %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type A of integer;
type B of A;
type C of B;
