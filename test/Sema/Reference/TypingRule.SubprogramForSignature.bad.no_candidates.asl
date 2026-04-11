// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func add_10(x: integer) => integer
begin
    return x + 10;
end;

func main() => integer
begin
    - = add_10(5.0);
    return 0;
end;
