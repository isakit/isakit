// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
var myData: bits(16) {
    [4] flag,
    [3:0, 5+:3] data,
    [3*:4] value
};
