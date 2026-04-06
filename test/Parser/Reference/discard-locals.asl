// XFAIL: *
// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
func main() => integer
begin
  let (-, -) = (1, 2);
  return 0;
end;
