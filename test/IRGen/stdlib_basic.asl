// RUN: %aslc --emit-mlir %s | %sl-opt | FileCheck %s

func TestUInt(x: bits(8)) => integer
begin
  return UInt(x);
end;

func TestSInt(x: bits(8)) => integer
begin
  return SInt(x);
end;

func TestMinMax(a: integer, b: integer) => (integer, integer)
begin
  return (Min(a, b), Max(a, b));
end;

func TestAbs(x: integer) => integer
begin
  return Abs(x);
end;

func TestZeroExtend(x: bits(8)) => bits(16)
begin
  return ZeroExtend{16}(x);
end;

func TestSignExtend(x: bits(8)) => bits(16)
begin
  return SignExtend{16}(x);
end;

func TestOnesZeros() => (bits(8), bits(8))
begin
  return (Ones{8}(), Zeros{8}());
end;

func TestIsZero(x: bits(8)) => boolean
begin
  return IsZero(x);
end;

func TestIsOnes(x: bits(8)) => boolean
begin
  return IsOnes(x);
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @TestIsOnes
// CHECK: ap.bits.from_static
// CHECK: call @IsOnes

// CHECK-LABEL: func.func private @TestIsZero
// CHECK: ap.bits.from_static
// CHECK: call @IsZero

// CHECK-LABEL: func.func private @TestOnesZeros
// CHECK: call @Ones
// CHECK: call @Zeros

// CHECK-LABEL: func.func private @TestSignExtend
// CHECK: ap.bits.from_static
// CHECK: call @SignExtend

// CHECK-LABEL: func.func private @TestZeroExtend
// CHECK: ap.bits.from_static
// CHECK: call @ZeroExtend

// CHECK-LABEL: func.func private @TestAbs
// CHECK: call @"Abs-1"

// CHECK-LABEL: func.func private @TestMinMax
// CHECK: call @"Min-1"
// CHECK: call @"Max-1"

// CHECK-LABEL: func.func private @TestSInt
// CHECK: ap.extsi %{{.*}} : i8 -> !ap.int

// CHECK-LABEL: func.func private @TestUInt
// CHECK: ap.extui %{{.*}} : i8 -> !ap.int
