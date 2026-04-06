// XFAIL: *
// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
var pattern: bits(4) = '0001';
var _okay: integer = 1;
var __reserved: integer = 2;
func main() => integer
begin
  println(pattern);
  println(_okay);
  println(__reserved);
  return 0;
end;
