// RUN: %aslkit --sema %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
func main() => integer
begin
  println "Hello, world!";
  return 0;
end;
