// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
func main() => integer
begin
    // Pending-constrained integer types are illegal
    // in right-hand-side expressions.
    var x : integer{1..2} = 3 as integer{};
    return 0;
end;
