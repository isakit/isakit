// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
func main () => integer
begin
  let x = 3;
  assert x == 3;

  return 0;
end;
