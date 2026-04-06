// RUN: %aslkit --sema %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
func arguments(b: boolean, i: integer, r: real)
begin
    - = b;
    - = i;
    - = r;
end;
