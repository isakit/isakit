// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
func main() => integer
begin
    // Illegal: only global constant storage elements are allowed.
    constant c3 = 5;
    return 0;
end;
