// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
pure func X(a: integer) => integer
begin
  return 0;
end;

func X(b: boolean) // Illegal: differing qualifier to the function `X`
begin
  pass;
end;
