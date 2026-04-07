// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK-LABEL: func.func private @AssertPositive
// CHECK:   asl.gt_int
// CHECK:   asl.assert
func AssertPositive(x : integer)
begin
  assert x > 0;
end;
