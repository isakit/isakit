// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
// XFAIL: *
func (x: record { a: integer, b: boolean }) => integer
begin return 0; end;
