// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
type X of record;
