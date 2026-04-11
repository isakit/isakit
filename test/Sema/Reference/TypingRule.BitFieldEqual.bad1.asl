// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func main() => integer
begin
    // Illegal: bitfields of the same name must have the same slices.
    var x : bits(64) { [1] data } = Zeros{64} as bits(64) { [2] data };
    return 0;
end;
