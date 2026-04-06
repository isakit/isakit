// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
func internal_function(x : integer)
begin
    pragma implementation_hidden x + 1;
end;
