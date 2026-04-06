// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
func main() => integer
begin
  let a, b = foo();
end;
