// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type Nested_Type of bits(2) {
    [1:0] sub {
        [0,1] common
    },
    [1:0] common
};
