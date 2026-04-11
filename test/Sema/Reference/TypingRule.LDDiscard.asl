// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
func main () => integer
begin

  let - = 42;
  var - = 42;
  constant - = 42;
  let - = "abc";
  let - = '101010';

  return 0;
end;
