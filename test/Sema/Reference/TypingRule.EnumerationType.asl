// RUN: %aslc --type-check-only %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type Color of enumeration { RED, BLACK } ;

func main () => integer
begin
  assert (RED != BLACK);
  return 0;
end;
