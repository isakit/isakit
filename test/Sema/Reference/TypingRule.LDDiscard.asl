// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
// XFAIL: *
func main () => integer
begin

  let - = 42;
  var - = 42;
  constant - = 42;
  let - = "abc";
  let - = '101010';

  return 0;
end;
