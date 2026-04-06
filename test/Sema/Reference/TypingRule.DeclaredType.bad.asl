// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
func main() => integer
begin
    var x = 20 as MyInt;
    return 0;
end;
