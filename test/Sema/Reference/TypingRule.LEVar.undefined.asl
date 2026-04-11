// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
func main() => integer
begin
    x = 42;
    return 0;
end;
