// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
type MyRecord of record {v: integer, b: boolean, v: real};
