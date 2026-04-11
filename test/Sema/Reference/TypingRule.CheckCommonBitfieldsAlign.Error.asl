// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
type Nested_Type of bits(2) {
    [1:0] sub {
        [0,1] common
    },
    [1:0] common
};
