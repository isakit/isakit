// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
func (x: record { a: integer, b: boolean }) => integer
begin return 0; end;
