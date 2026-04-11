// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
type Color of enumeration {RED, GREEN, BLUE};

func main() => integer
begin
    var x : array[[Color]] of integer;
    x.RED = 42;
    return 0;
end;
