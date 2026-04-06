// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
var myData: bits(16) {
    [4] flag,
    [3:0, 5+:3] data,
    [3*:5] value // Illegal: position 19 exceeds 15
};
