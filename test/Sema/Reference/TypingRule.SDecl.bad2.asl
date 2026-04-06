// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
func main() => integer
begin
    // Illegal: mutable storage elements require initialization.
    let y: integer;
    return 0;
end;
