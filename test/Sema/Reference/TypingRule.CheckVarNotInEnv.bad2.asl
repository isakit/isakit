// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func main() => integer
begin
    var x, y, y: integer;
    return 0;
end;
