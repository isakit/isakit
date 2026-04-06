// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
let x = 0xh12;
