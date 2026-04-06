// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
constant FIVE = 5;
constant SEVEN = 7;
let g = 3;

func main() => integer
begin
    var a : integer{FIVE.. SEVEN}; // { Other(FIVE), Other(SEVEN) }
    var b : integer{g}; // { Other(g) }
    return 0;
end;
