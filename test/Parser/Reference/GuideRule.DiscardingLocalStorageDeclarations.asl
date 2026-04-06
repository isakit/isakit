// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
func main () => integer
begin

  let - = 42;
  var - = TRUE;
  constant - = "abc";
  let (-, -, -) = ('1', 1.0, 1);

  return 0;
end;

