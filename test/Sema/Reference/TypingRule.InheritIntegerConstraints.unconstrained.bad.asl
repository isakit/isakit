// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func main() => integer
begin
    var a : integer;
    // The following is illegal as 'a' is not a constrained integer.
    var g : integer{} = a;
    return 0;
end;
