// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
func main() => integer
begin
  let x = 3 DIV 0.0;
  return 0;
end;
