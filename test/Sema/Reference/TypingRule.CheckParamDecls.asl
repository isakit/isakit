// RUN: %aslc --type-check-only %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
func getDefault{N}() => bits(N)
begin
    return Zeros{N};
end;
