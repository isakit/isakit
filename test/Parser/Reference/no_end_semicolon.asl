// RUN: %not %aslkit --parse %s 2>&1 | FileCheck %s
// CHECK: error:
func main () => integer
begin
  if TRUE then
     print("test");
  end
  return 0;
end
