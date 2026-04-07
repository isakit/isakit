// RUN: %aslkit --emit-aslir -O --gc-functions --entry=Public1,Public2 -Wa,--no-stdlib %s | FileCheck %s

// CHECK: func.func @Public1
func Public1() => integer
begin
  return 1;
end;

// CHECK: func.func @Public2
func Public2() => integer
begin
  return 2;
end;

// CHECK-NOT: func.func {{.*}}@Dead
func Dead() => integer
begin
  return 3;
end;
