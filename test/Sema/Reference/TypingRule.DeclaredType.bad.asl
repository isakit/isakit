// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
func main() => integer
begin
    var x = 20 as MyInt;
    return 0;
end;
