// RUN: %aslc --emit-mlir %s | %sl-opt | FileCheck %s

func TestFloorLog2(x: integer) => integer
begin
  return FloorLog2(x);
end;

func TestCeilLog2(x: integer) => integer
begin
  return CeilLog2(x);
end;

func TestIsEven(x: integer) => boolean
begin
  return IsEven(x);
end;

func TestIsOdd(x: integer) => boolean
begin
  return IsOdd(x);
end;

func TestIsPow2(x: integer) => boolean
begin
  return IsPow2(x);
end;

func TestAlign(x: integer, sz: integer) => (integer, integer)
begin
  return (AlignDownSize(x, sz), AlignUpSize(x, sz));
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @TestAlign
// CHECK: call @"AlignDownSize-1"
// CHECK: call @"AlignUpSize-1"

// CHECK-LABEL: func.func private @TestIsPow2
// CHECK: call @IsPow2

// CHECK-LABEL: func.func private @TestIsOdd
// CHECK: call @IsOdd

// CHECK-LABEL: func.func private @TestIsEven
// CHECK: call @IsEven

// CHECK-LABEL: func.func private @TestCeilLog2
// CHECK: call @CeilLog2

// CHECK-LABEL: func.func private @TestFloorLog2
// CHECK: call @FloorLog2
