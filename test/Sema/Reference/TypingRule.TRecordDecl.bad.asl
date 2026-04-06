// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
type MyRecord of record {v: integer, b: boolean, v: real};
