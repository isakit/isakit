// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
let g : integer{0..10} = 1;

// Illegal as `g` is not pure.
type Data of bits(g * 2) {
    [0] LSB
};
