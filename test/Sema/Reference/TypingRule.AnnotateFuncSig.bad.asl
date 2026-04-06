// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
var W = 400;

// Illegal: limit expressions must be constrained.
func signature_example(bv: bits(8)) => bits(16) recurselimit(W)
begin
    return bv :: Ones{8};
end;
