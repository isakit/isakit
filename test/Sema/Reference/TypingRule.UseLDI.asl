// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
func main () => integer
begin
  let i = 32; // { Other(i) }
  var (x, y, z) = (0, 1, 2); // { Other(x), Other(y), Other(z) }

  return 0;
end;
