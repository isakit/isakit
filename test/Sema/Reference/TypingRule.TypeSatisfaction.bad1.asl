// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func foo{N, M}(bv1: bits(N), bv2: bits(M))
begin
    var a: integer{0..N};
    var b: integer{0..M};
    a = b; // Illegal
end;
