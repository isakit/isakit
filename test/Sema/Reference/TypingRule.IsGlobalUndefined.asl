// RUN: %aslkit --sema %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
var X = TRUE;

func Y()
begin
  pass;
end;
