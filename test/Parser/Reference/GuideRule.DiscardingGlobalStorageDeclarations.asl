// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
let - = 42;
var - = TRUE;
constant - = "abc";
config - = 1.0;
