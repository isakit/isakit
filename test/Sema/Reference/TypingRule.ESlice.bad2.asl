// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func main() => integer
begin
    // Illeal, since 5.0 is neither a bitvector type nor a integer type.
    let x = 5.0[2:0];
    return 0;
end;
