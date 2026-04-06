// RUN: %aslkit --sema %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
func getDefault{N}() => bits(N)
begin
    return Zeros{N};
end;
