// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
let x_foo = 213;
let x = 0x_foo;
