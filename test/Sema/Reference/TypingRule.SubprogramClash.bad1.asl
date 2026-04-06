// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
pure func X(a: integer) => integer
begin
  return 0;
end;

func X(b: boolean) // Illegal: differing qualifier to the function `X`
begin
  pass;
end;
