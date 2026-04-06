// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
let x = if TRUE then 1 elsif FALSE then 2 else 3;
