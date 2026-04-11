// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
func main() => integer
begin
  let x = 3 DIV 0.0;
  return 0;
end;
