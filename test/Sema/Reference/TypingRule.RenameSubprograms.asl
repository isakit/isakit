// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
impdef func Foo() => boolean
begin
  return 1;
end;

implementation func Foo() => boolean
begin
  return TRUE;
end;
