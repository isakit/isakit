// RUN: %aslkit --sema %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type SyntaxException of exception { message: string };
type PointRecord of record { x: real, y: real, z: real };
