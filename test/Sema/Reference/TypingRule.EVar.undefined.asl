// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
func main() => integer
begin
    var x = t;
    return 0;
end;
