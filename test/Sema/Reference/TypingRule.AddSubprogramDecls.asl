// RUN: %aslc --type-check-only %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
func increment(x: integer) => integer
begin
    return x + 1;
end;

func increment(r: real) => real
begin
    return r + 1.0;
end;
