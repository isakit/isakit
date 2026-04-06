// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
type MyRecord of record {v: integer, b: boolean, v: real};
