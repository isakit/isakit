// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK-LABEL: func.func private @AssertPositive
// CHECK:   asl.gt_int
// CHECK:   asl.assert
func AssertPositive(x : integer)
begin
  assert x > 0;
end;

// Asserting type conversion (expr as ty) is a no-op for integer constraints.
// CHECK-LABEL: func.func private @TypeConversion
// CHECK-NOT: asl.assert
// CHECK:   asl.add_int
// CHECK:   return
func TypeConversion(x : integer, y : integer) => integer
begin
  return (x + y) as integer{0..255};
end;
