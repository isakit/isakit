// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
func main() => integer
begin
    // Illegal: mutable storage elements require initialization.
    let y: integer;
    return 0;
end;
