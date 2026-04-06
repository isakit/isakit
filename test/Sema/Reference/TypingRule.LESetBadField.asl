// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type Color of enumeration {RED, GREEN, BLUE};

func main() => integer
begin
    var x : array[[Color]] of integer;
    x.RED = 42;
    return 0;
end;
