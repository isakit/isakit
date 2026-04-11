// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
var myData: bits(16) {
    [4] flag,
    [3:0, 5+:3] data,
    [3*:5] value // Illegal: position 19 exceeds 15
};
