// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
let g : integer{0..10} = 1;

// Illegal as `g` is not pure.
type Data of bits(g * 2) {
    [0] LSB
};
