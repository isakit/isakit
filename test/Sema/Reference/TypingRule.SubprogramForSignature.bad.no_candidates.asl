// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
func add_10(x: integer) => integer
begin
    return x + 10;
end;

func main() => integer
begin
    - = add_10(5.0);
    return 0;
end;
