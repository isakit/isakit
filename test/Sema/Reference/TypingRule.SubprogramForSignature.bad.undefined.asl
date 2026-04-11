// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
func main() => integer
begin
    - = add_10(5);
    return 0;
end;
